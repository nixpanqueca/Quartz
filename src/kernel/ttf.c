/* Cubic System Software - TrueType font rendering */
/* Parses cmap/glyf/head/hhea/maxp/hmtx/loca straight out of the module
 * GRUB loaded, flattens the quadratic outlines and rasterises them with 4x4
 * supersampling, blended over whatever is already on screen. No hinting,
 * no kerning: good enough for UI text and much prettier than an 8x8 bitmap.
 * Single-threaded static scratch throughout, like the rest of the kernel. */

#include "ttf.h"
#include "framebuffer.h"
#include "fs.h"

#define SS             4               /* supersampling per axis (4x4 = 16) */
#define MAX_POINTS     1024
#define MAX_CONTOURS   256
#define MAX_EDGES      4096
#define MAX_GLYPH_W    256
#define MAX_GLYPH_H    256
#define MAX_DEPTH      4

static const uint8_t* font_data = 0;
static uint32_t font_size = 0;
static int      font_loaded = 0;

static uint32_t tab_cmap = 0, tab_glyf = 0, tab_head = 0, tab_hhea = 0;
static uint32_t tab_maxp = 0, tab_hmtx = 0, tab_loca = 0;
static uint32_t cmap_sub = 0;
static int      cmap_format = 0;

static uint16_t units_per_em = 0;
static uint16_t num_glyphs = 0;
static uint16_t num_hmetrics = 0;
static int16_t  font_ascent = 0;
static int      loc_format = 0;

/* ---- Big-endian readers (TrueType is network order) ---- */

static uint16_t rd16(const uint8_t* p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static int16_t rd16s(const uint8_t* p) {
    return (int16_t)rd16(p);
}

static uint32_t rd32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int tag_eq(const uint8_t* p, const char* tag) {
    return p[0] == (uint8_t)tag[0] && p[1] == (uint8_t)tag[1] &&
           p[2] == (uint8_t)tag[2] && p[3] == (uint8_t)tag[3];
}

/* ---- Loading ---- */

static int find_table(const char* tag, uint32_t* offset) {
    uint16_t count = rd16(font_data + 4);

    for (uint16_t i = 0; i < count; i++) {
        const uint8_t* rec = font_data + 12 + (uint32_t)i * 16;

        if (tag_eq(rec, tag)) {
            *offset = rd32(rec + 8);
            return 1;
        }
    }
    return 0;
}

int ttf_load(const char* path) {
    const fs_file_t* file = fs_find(path);

    if (!file)
        return 0;

    font_data = (const uint8_t*)(uintptr_t)file->mod_start;
    font_size = fs_size(file);
    font_loaded = 0;

    if (font_size < 12)
        return 0;

    if (!find_table("glyf", &tab_glyf) || !find_table("loca", &tab_loca) ||
        !find_table("head", &tab_head) || !find_table("hhea", &tab_hhea) ||
        !find_table("maxp", &tab_maxp) || !find_table("hmtx", &tab_hmtx) ||
        !find_table("cmap", &tab_cmap))
        return 0;

    units_per_em = rd16(font_data + tab_head + 18);
    if (units_per_em == 0)
        return 0;

    loc_format = rd16s(font_data + tab_head + 50);
    font_ascent = rd16s(font_data + tab_hhea + 4);
    num_hmetrics = rd16(font_data + tab_hhea + 34);
    num_glyphs = rd16(font_data + tab_maxp + 4);

    /* Pick the best cmap subtable: format 12 (full Unicode) first. */
    int best_score = -1;
    uint16_t tables = rd16(font_data + tab_cmap + 2);

    for (uint16_t i = 0; i < tables; i++) {
        const uint8_t* rec = font_data + tab_cmap + 4 + (uint32_t)i * 8;
        uint16_t platform = rd16(rec);
        uint16_t encoding = rd16(rec + 2);
        uint32_t off = tab_cmap + rd32(rec + 4);
        uint16_t format = rd16(font_data + off);

        int score = -1;
        if (format == 12) {
            if (platform == 3 && encoding == 10) score = 3;
            else if (platform == 0) score = 2;
            else score = 1;
        } else if (format == 4) {
            score = 0;
        }

        if (score > best_score) {
            best_score = score;
            cmap_sub = off;
            cmap_format = format;
        }
    }

    if (best_score < 0)
        return 0;

    font_loaded = 1;
    return 1;
}

int ttf_loaded(void) {
    return font_loaded;
}

/* ---- cmap ---- */

static uint32_t cmap_glyph(uint32_t cp) {
    if (cmap_format == 12) {
        uint32_t groups = rd32(font_data + cmap_sub + 12);

        for (uint32_t i = 0; i < groups; i++) {
            const uint8_t* g = font_data + cmap_sub + 16 + i * 12;
            uint32_t start = rd32(g);

            if (cp < start)
                return 0;
            if (cp <= rd32(g + 4))
                return rd32(g + 8) + (cp - start);
        }
        return 0;
    }

    /* Format 4 (BMP). */
    uint32_t seg_count = rd16(font_data + cmap_sub + 6) / 2;
    uint32_t end_off = cmap_sub + 14;
    uint32_t start_off = end_off + seg_count * 2 + 2;
    uint32_t delta_off = start_off + seg_count * 2;
    uint32_t range_off = delta_off + seg_count * 2;

    uint32_t seg = 0;
    while (seg < seg_count && rd16(font_data + end_off + seg * 2) < cp)
        seg++;

    if (seg >= seg_count)
        return 0;

    uint32_t start = rd16(font_data + start_off + seg * 2);
    if (cp < start)
        return 0;

    int16_t delta = rd16s(font_data + delta_off + seg * 2);
    uint16_t ro = rd16(font_data + range_off + seg * 2);

    if (ro == 0)
        return (cp + (uint32_t)(int32_t)delta) & 0xFFFFu;

    uint32_t at = range_off + seg * 2 + ro + (cp - start) * 2;
    uint32_t gid = rd16(font_data + at);

    if (gid)
        gid = (gid + (uint32_t)(int32_t)delta) & 0xFFFFu;

    return gid;
}

static uint32_t glyph_advance(uint32_t gid) {
    if (num_hmetrics == 0)
        return 0;

    uint32_t idx = (gid < num_hmetrics) ? gid : (uint32_t)(num_hmetrics - 1);
    return rd16(font_data + tab_hmtx + idx * 4);
}

static uint32_t glyph_offset(uint32_t gid) {
    if (loc_format == 0)
        return (uint32_t)rd16(font_data + tab_loca + gid * 2) * 2u;

    return rd32(font_data + tab_loca + gid * 4);
}

/* ---- Outline loading (simple + composite glyphs) ---- */

typedef struct {
    float x, y;
    uint8_t on;
} tpoint_t;

typedef struct {
    float a, b, c, d, tx, ty;
} xform_t;

static tpoint_t points[MAX_POINTS];
static uint16_t ends[MAX_CONTOURS];
static int npoints = 0;
static int ncontours = 0;

/* Scratch for simple-glyph decoding. Composite glyphs recurse through
 * load_glyph, but only simple glyphs touch these, one at a time. */
static uint8_t  scratch_flags[MAX_POINTS];
static int32_t  scratch_x[MAX_POINTS];
static int32_t  scratch_y[MAX_POINTS];

static xform_t xform_compose(const xform_t* outer, const xform_t* inner) {
    xform_t r;

    r.a = outer->a * inner->a + outer->b * inner->c;
    r.b = outer->a * inner->b + outer->b * inner->d;
    r.c = outer->c * inner->a + outer->d * inner->c;
    r.d = outer->c * inner->b + outer->d * inner->d;
    r.tx = outer->a * inner->tx + outer->b * inner->ty + outer->tx;
    r.ty = outer->c * inner->tx + outer->d * inner->ty + outer->ty;

    return r;
}

static void load_glyph(uint32_t gid, const xform_t* xf, int depth) {
    if (gid >= num_glyphs || depth > MAX_DEPTH)
        return;

    uint32_t off = glyph_offset(gid);
    uint32_t next = glyph_offset(gid + 1);
    if (next <= off)
        return;                     /* empty glyph (e.g. space) */

    const uint8_t* g = font_data + tab_glyf + off;
    int16_t contour_count = rd16s(g);

    if (contour_count > 0) {
        if (ncontours + (int)contour_count > MAX_CONTOURS)
            return;

        uint16_t last = rd16(g + 10 + (contour_count - 1) * 2);
        int total = (int)last + 1;

        if (total <= 0 || npoints + total > MAX_POINTS)
            return;

        uint32_t pos = 10 + (uint32_t)contour_count * 2;
        uint16_t instructions = rd16(g + pos);
        pos += 2 + instructions;

        /* Flags, with repeat bits expanded. */
        int i = 0;
        while (i < total) {
            uint8_t flag = g[pos++];
            scratch_flags[i++] = flag;

            if (flag & 0x08) {
                uint8_t repeat = g[pos++];
                while (repeat-- > 0 && i < total)
                    scratch_flags[i++] = flag;
            }
        }

        int32_t x = 0;
        for (int k = 0; k < total; k++) {
            uint8_t flag = scratch_flags[k];

            if (flag & 0x02) {                  /* x-short */
                int32_t dx = g[pos++];
                x += (flag & 0x10) ? dx : -dx;
            } else if (!(flag & 0x04)) {        /* x is same */
                x += rd16s(g + pos);
                pos += 2;
            }
            scratch_x[k] = x;
        }

        int32_t y = 0;
        for (int k = 0; k < total; k++) {
            uint8_t flag = scratch_flags[k];

            if (flag & 0x20) {                  /* y-short */
                int32_t dy = g[pos++];
                y += (flag & 0x40) ? dy : -dy;
            } else if (!(flag & 0x80)) {        /* y is same */
                y += rd16s(g + pos);
                pos += 2;
            }
            scratch_y[k] = y;
        }

        for (int k = 0; k < total; k++) {
            float fx = (float)scratch_x[k];
            float fy = (float)scratch_y[k];

            points[npoints].x = xf->a * fx + xf->b * fy + xf->tx;
            points[npoints].y = xf->c * fx + xf->d * fy + xf->ty;
            points[npoints].on = (uint8_t)(scratch_flags[k] & 0x01);
            npoints++;
        }

        for (int c = 0; c < contour_count; c++)
            ends[ncontours++] =
                (uint16_t)(npoints - total + rd16(g + 10 + (uint32_t)c * 2));

        return;
    }

    if (contour_count == 0)
        return;

    /* Composite glyph. */
    uint32_t pos = 10;

    for (;;) {
        uint16_t flags = rd16(g + pos);
        uint32_t comp = rd16(g + pos + 2);
        pos += 4;

        int32_t dx = 0, dy = 0;
        if (flags & 0x01) {
            dx = rd16s(g + pos);
            dy = rd16s(g + pos + 2);
            pos += 4;
        } else {
            dx = (int8_t)g[pos];
            dy = (int8_t)g[pos + 1];
            pos += 2;
        }

        if (!(flags & 0x02))
            dx = dy = 0;            /* point matching unsupported */

        xform_t inner;
        inner.a = 1.0f; inner.b = 0.0f; inner.c = 0.0f; inner.d = 1.0f;
        inner.tx = (float)dx;
        inner.ty = (float)dy;

        if (flags & 0x08) {                     /* uniform scale */
            float s = (float)rd16s(g + pos) / 16384.0f;
            pos += 2;
            inner.a = s;
            inner.d = s;
        } else if (flags & 0x40) {              /* x/y scale */
            inner.a = (float)rd16s(g + pos) / 16384.0f;
            inner.d = (float)rd16s(g + pos + 2) / 16384.0f;
            pos += 4;
        } else if (flags & 0x80) {              /* 2x2 matrix */
            inner.a = (float)rd16s(g + pos) / 16384.0f;
            inner.b = (float)rd16s(g + pos + 2) / 16384.0f;
            inner.c = (float)rd16s(g + pos + 4) / 16384.0f;
            inner.d = (float)rd16s(g + pos + 6) / 16384.0f;
            pos += 8;
        }

        xform_t combined = xform_compose(xf, &inner);
        load_glyph(comp, &combined, depth + 1);

        if (!(flags & 0x20))        /* no more components */
            break;
    }
}

/* ---- Flattening outlines to edges (pixel space, y down, baseline = 0) ---- */

typedef struct {
    float x0, y0, x1, y1;
} edge_t;

static edge_t edges[MAX_EDGES];
static int nedges = 0;

static void add_edge(float x0, float y0, float x1, float y1) {
    if (nedges >= MAX_EDGES)
        return;

    edges[nedges].x0 = x0;
    edges[nedges].y0 = y0;
    edges[nedges].x1 = x1;
    edges[nedges].y1 = y1;
    nedges++;
}

/* Manhattan length: only used to pick a subdivision count, so an estimate
 * is fine (and there is no libm in a freestanding kernel). */
static float dist_px(float ax, float ay, float bx, float by) {
    float dx = bx - ax;
    float dy = by - ay;
    if (dx < 0.0f) dx = -dx;
    if (dy < 0.0f) dy = -dy;
    return dx + dy;
}

static void add_line_px(float ax, float ay, float bx, float by) {
    add_edge(ax, ay, bx, by);
}

static void add_quad_px(float x0, float y0, float cx, float cy,
                        float x1, float y1) {
    float len = dist_px(x0, y0, cx, cy) + dist_px(cx, cy, x1, y1);
    int steps = (int)(len * 0.6f);

    if (steps < 3) steps = 3;
    if (steps > 32) steps = 32;

    float px = x0, py = y0;

    for (int i = 1; i <= steps; i++) {
        float t = (float)i / (float)steps;
        float u = 1.0f - t;
        float qx = u * u * x0 + 2.0f * u * t * cx + t * t * x1;
        float qy = u * u * y0 + 2.0f * u * t * cy + t * t * y1;
        add_edge(px, py, qx, qy);
        px = qx;
        py = qy;
    }
}

static void flatten_contour(int start, int end, float scale) {
    int n = end - start + 1;
    if (n <= 0)
        return;

    /* Anchor: an on-curve point to start from. */
    float anchor_x, anchor_y;
    int start_idx;

    if (points[start].on) {
        anchor_x = points[start].x;
        anchor_y = points[start].y;
        start_idx = start + 1;
    } else if (points[end].on) {
        anchor_x = points[end].x;
        anchor_y = points[end].y;
        start_idx = start;
    } else {
        anchor_x = 0.5f * (points[start].x + points[end].x);
        anchor_y = 0.5f * (points[start].y + points[end].y);
        start_idx = start;
    }

    /* To pixel space: x right, y down from the baseline. */
    float ax = anchor_x * scale;
    float ay = -anchor_y * scale;

    float prev_x = ax, prev_y = ay;
    float offs[64][2];
    int noffs = 0;

    int total = n - (points[start].on || points[end].on ? 1 : 0);

    for (int k = 0; k < total; k++) {
        int idx = start + ((start_idx - start + k) % n);
        float px = points[idx].x * scale;
        float py = -points[idx].y * scale;

        if (points[idx].on) {
            if (noffs == 0) {
                add_line_px(prev_x, prev_y, px, py);
            } else if (noffs == 1) {
                add_quad_px(prev_x, prev_y, offs[0][0], offs[0][1], px, py);
            } else {
                float cur_x = prev_x, cur_y = prev_y;
                for (int j = 0; j + 1 < noffs; j++) {
                    float mx = 0.5f * (offs[j][0] + offs[j + 1][0]);
                    float my = 0.5f * (offs[j][1] + offs[j + 1][1]);
                    add_quad_px(cur_x, cur_y, offs[j][0], offs[j][1], mx, my);
                    cur_x = mx;
                    cur_y = my;
                }
                add_quad_px(cur_x, cur_y, offs[noffs - 1][0], offs[noffs - 1][1], px, py);
            }
            prev_x = px;
            prev_y = py;
            noffs = 0;
        } else if (noffs < 64) {
            offs[noffs][0] = px;
            offs[noffs][1] = py;
            noffs++;
        }
    }

    /* Close back to the anchor. */
    if (noffs == 0) {
        add_line_px(prev_x, prev_y, ax, ay);
    } else if (noffs == 1) {
        add_quad_px(prev_x, prev_y, offs[0][0], offs[0][1], ax, ay);
    } else {
        float cur_x = prev_x, cur_y = prev_y;
        for (int j = 0; j + 1 < noffs; j++) {
            float mx = 0.5f * (offs[j][0] + offs[j + 1][0]);
            float my = 0.5f * (offs[j][1] + offs[j + 1][1]);
            add_quad_px(cur_x, cur_y, offs[j][0], offs[j][1], mx, my);
            cur_x = mx;
            cur_y = my;
        }
        add_quad_px(cur_x, cur_y, offs[noffs - 1][0], offs[noffs - 1][1], ax, ay);
    }
}

/* ---- Rasterisation (4x4 supersampling, even-odd scanline fill) ---- */

static uint8_t coverage[MAX_GLYPH_W * MAX_GLYPH_H];
static float xints[MAX_EDGES];

static void sort_floats(float* a, int n) {
    for (int i = 1; i < n; i++) {
        float v = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > v) {
            a[j + 1] = a[j];
            j--;
        }
        a[j + 1] = v;
    }
}

static void draw_glyph(uint32_t gid, float pen_x, float baseline_y,
                       float scale, uint32_t color) {
    npoints = 0;
    ncontours = 0;
    nedges = 0;

    xform_t identity;
    identity.a = 1.0f; identity.b = 0.0f; identity.c = 0.0f; identity.d = 1.0f;
    identity.tx = 0.0f; identity.ty = 0.0f;

    load_glyph(gid, &identity, 0);

    int start = 0;
    for (int c = 0; c < ncontours; c++) {
        flatten_contour(start, ends[c], scale);
        start = ends[c] + 1;
    }

    if (nedges == 0)
        return;

    float min_x = edges[0].x0, max_x = edges[0].x0;
    float min_y = edges[0].y0, max_y = edges[0].y0;

    for (int i = 0; i < nedges; i++) {
        if (edges[i].x0 < min_x) min_x = edges[i].x0;
        if (edges[i].x1 < min_x) min_x = edges[i].x1;
        if (edges[i].x0 > max_x) max_x = edges[i].x0;
        if (edges[i].x1 > max_x) max_x = edges[i].x1;
        if (edges[i].y0 < min_y) min_y = edges[i].y0;
        if (edges[i].y1 < min_y) min_y = edges[i].y1;
        if (edges[i].y0 > max_y) max_y = edges[i].y0;
        if (edges[i].y1 > max_y) max_y = edges[i].y1;
    }

    int gx0 = (int)min_x;
    if ((float)gx0 > min_x) gx0--;
    int gy0 = (int)min_y;
    if ((float)gy0 > min_y) gy0--;
    int gx1 = (int)max_x;
    if ((float)gx1 < max_x) gx1++;
    int gy1 = (int)max_y;
    if ((float)gy1 < max_y) gy1++;

    int gw = gx1 - gx0;
    int gh = gy1 - gy0;

    if (gw <= 0 || gh <= 0 || gw > MAX_GLYPH_W || gh > MAX_GLYPH_H)
        return;

    for (int i = 0; i < gw * gh; i++)
        coverage[i] = 0;

    int subrows = gh * SS;

    for (int sub = 0; sub < subrows; sub++) {
        float ys = (float)gy0 + ((float)sub + 0.5f) / (float)SS;
        int nx = 0;

        for (int e = 0; e < nedges; e++) {
            float y0 = edges[e].y0, y1 = edges[e].y1;
            if ((y0 <= ys && ys < y1) || (y1 <= ys && ys < y0)) {
                float t = (ys - y0) / (y1 - y0);
                if (nx < MAX_EDGES)
                    xints[nx++] = edges[e].x0 + t * (edges[e].x1 - edges[e].x0);
            }
        }

        sort_floats(xints, nx);

        int row = sub / SS;

        for (int p = 0; p + 1 < nx; p += 2) {
            float xa = xints[p], xb = xints[p + 1];
            int subcols = gw * SS;

            for (int sc = 0; sc < subcols; sc++) {
                float xs = (float)gx0 + ((float)sc + 0.5f) / (float)SS;
                if (xs >= xa && xs < xb)
                    coverage[row * gw + sc / SS]++;
            }
        }
    }

    int origin_x = (int)(pen_x >= 0.0f ? pen_x : pen_x - 0.999f);
    int origin_y = (int)(baseline_y >= 0.0f ? baseline_y : baseline_y - 0.999f);

    uint32_t sr = (color >> 16) & 0xFFu;
    uint32_t sg = (color >> 8) & 0xFFu;
    uint32_t sb = color & 0xFFu;

    for (int gy = 0; gy < gh; gy++) {
        int sy = origin_y + gy0 + gy;
        if (sy < 0 || sy >= (int)fb_height)
            continue;

        for (int gx = 0; gx < gw; gx++) {
            uint32_t cov = coverage[gy * gw + gx];
            if (cov == 0)
                continue;

            int sx = origin_x + gx0 + gx;
            if (sx < 0 || sx >= (int)fb_width)
                continue;

            uint32_t dst = fb_getpixel((uint32_t)sx, (uint32_t)sy);
            uint32_t inv = (uint32_t)(SS * SS) - cov;
            uint32_t r = (sr * cov + ((dst >> 16) & 0xFFu) * inv) / (uint32_t)(SS * SS);
            uint32_t g = (sg * cov + ((dst >> 8) & 0xFFu) * inv) / (uint32_t)(SS * SS);
            uint32_t b = (sb * cov + (dst & 0xFFu) * inv) / (uint32_t)(SS * SS);

            fb_putpixel((uint32_t)sx, (uint32_t)sy, (r << 16) | (g << 8) | b);
        }
    }
}

/* ---- UTF-8 ---- */

static uint32_t decode_utf8(const char** pp) {
    const uint8_t* p = (const uint8_t*)*pp;
    uint8_t c = p[0];

    if (c < 0x80) {
        *pp += 1;
        return c;
    }

    if (c >= 0xC2 && c < 0xE0 && (p[1] & 0xC0) == 0x80) {
        *pp += 2;
        return ((uint32_t)(c & 0x1F) << 6) | (uint32_t)(p[1] & 0x3F);
    }

    if (c >= 0xE0 && c < 0xF0 && (p[1] & 0xC0) == 0x80 &&
        (p[2] & 0xC0) == 0x80) {
        *pp += 3;
        return ((uint32_t)(c & 0x0F) << 12) |
               ((uint32_t)(p[1] & 0x3F) << 6) | (uint32_t)(p[2] & 0x3F);
    }

    if (c >= 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 &&
        (p[3] & 0xC0) == 0x80) {
        *pp += 4;
        return ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(p[1] & 0x3F) << 12) |
               ((uint32_t)(p[2] & 0x3F) << 6) | (uint32_t)(p[3] & 0x3F);
    }

    *pp += 1;
    return 0xFFFD;
}

/* ---- Public text API ---- */

uint32_t ttf_text_width(const char* text, uint32_t pixel_size) {
    if (!font_loaded || units_per_em == 0)
        return 0;

    float scale = (float)pixel_size / (float)units_per_em;
    float width = 0.0f;

    while (*text) {
        uint32_t cp = decode_utf8(&text);
        width += (float)glyph_advance(cmap_glyph(cp)) * scale;
    }

    return (uint32_t)(width + 0.5f);
}

void ttf_draw_text(uint32_t x, uint32_t y, const char* text,
                   uint32_t pixel_size, uint32_t color) {
    if (!font_loaded || units_per_em == 0)
        return;

    float scale = (float)pixel_size / (float)units_per_em;
    float pen_x = (float)x;
    float baseline_y = (float)y + (float)font_ascent * scale;

    while (*text) {
        uint32_t cp = decode_utf8(&text);
        uint32_t gid = cmap_glyph(cp);

        draw_glyph(gid, pen_x, baseline_y, scale, color);
        pen_x += (float)glyph_advance(gid) * scale;
    }
}
