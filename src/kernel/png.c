/* Cubic System Software - PNG decoder */
/* 8-bit, non-interlaced PNGs: colour types 0 (gray), 2 (RGB), 3 (palette),
 * 4 (gray+alpha) and 6 (RGBA). The DEFLATE stream is inflated by hand
 * (stored, fixed and dynamic Huffman blocks), then the rows are unfiltered
 * and expanded to 0xAARRGGBB. No libc, no malloc: the buffers are static. */

#include "png.h"

/* Encoders split IDAT into many chunks (the wallpaper has 85). Store only
 * the first 16 and the inflate stream is truncated, so the limit has to be
 * generous. 512 chunks cost about 4 KB of static tables. */
#define PNG_MAX_IDAT 512

static uint32_t png_pixels[PNG_MAX_PIXELS];
/* Worst case is RGBA plus one filter byte per row, so the slack covers the
 * row overhead of the tallest possible image. */
static uint8_t  png_filtered[PNG_MAX_PIXELS * 4 + 2048];

/* ---- Big-endian reads (PNG stores chunk fields in network order) ---- */

static uint32_t rd32be(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

int png_peek_size(const uint8_t* data, uint32_t size,
                  uint32_t* out_width, uint32_t* out_height) {
    static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};

    if (size < 24)
        return 0;

    for (int i = 0; i < 8; i++)
        if (data[i] != signature[i])
            return 0;

    if (out_width) *out_width = rd32be(data + 16);
    if (out_height) *out_height = rd32be(data + 20);
    return 1;
}

/* ---- Bit reader over the IDAT chunks ---- */

typedef struct {
    const uint8_t* data[PNG_MAX_IDAT];
    uint32_t len[PNG_MAX_IDAT];
    int count;
    int idx;
    uint32_t pos;
    uint32_t bitbuf;
    int bitcnt;
} bitstream_t;

static int bs_byte(bitstream_t* s) {
    while (s->idx < s->count && s->pos >= s->len[s->idx]) {
        s->idx++;
        s->pos = 0;
    }

    if (s->idx >= s->count)
        return -1;

    return s->data[s->idx][s->pos++];
}

static int bs_bits(bitstream_t* s, int n) {
    while (s->bitcnt < n) {
        int b = bs_byte(s);
        if (b < 0)
            return -1;
        s->bitbuf |= (uint32_t)b << s->bitcnt;
        s->bitcnt += 8;
    }

    int value = (int)(s->bitbuf & ((1u << n) - 1u));
    s->bitbuf >>= n;
    s->bitcnt -= n;

    return value;
}

/* ---- Canonical Huffman ---- */

typedef struct {
    uint16_t count[16];
    uint16_t symbol[320];
} huffman_t;

static int huff_build(huffman_t* h, const uint8_t* lengths, int n) {
    for (int i = 0; i < 16; i++)
        h->count[i] = 0;

    for (int i = 0; i < n; i++)
        h->count[lengths[i]]++;

    h->count[0] = 0;

    int left = 1;
    for (int len = 1; len < 16; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0)
            return 0;               /* over-subscribed */
    }

    uint16_t offsets[16];
    offsets[1] = 0;
    for (int len = 1; len < 15; len++)
        offsets[len + 1] = (uint16_t)(offsets[len] + h->count[len]);

    for (int i = 0; i < n; i++) {
        if (lengths[i])
            h->symbol[offsets[lengths[i]]++] = (uint16_t)i;
    }

    return 1;
}

static int huff_decode(bitstream_t* s, const huffman_t* h) {
    int code = 0;
    int first = 0;
    int index = 0;

    for (int len = 1; len <= 15; len++) {
        int b = bs_bits(s, 1);
        if (b < 0)
            return -1;

        code |= b;

        if ((code - first) < h->count[len])
            return h->symbol[index + code - first];

        index += h->count[len];
        first = (first + h->count[len]) << 1;
        code <<= 1;
    }

    return -1;
}

/* ---- DEFLATE ---- */

static const uint16_t length_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};

static const uint8_t length_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};

static const uint16_t distance_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289,
    16385, 24577
};

static const uint8_t distance_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static int inflate_codes(bitstream_t* s, const huffman_t* lit,
                         const huffman_t* dist, uint8_t* out,
                         uint32_t out_max, uint32_t* out_pos) {
    for (;;) {
        int sym = huff_decode(s, lit);
        if (sym < 0)
            return 0;

        if (sym < 256) {
            if (*out_pos >= out_max)
                return 0;
            out[(*out_pos)++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 1;
        } else {
            sym -= 257;
            if (sym >= 29)
                return 0;

            int extra = bs_bits(s, length_extra[sym]);
            if (extra < 0)
                return 0;
            uint32_t length = length_base[sym] + (uint32_t)extra;

            int dsym = huff_decode(s, dist);
            if (dsym < 0 || dsym >= 30)
                return 0;

            int dextra = bs_bits(s, distance_extra[dsym]);
            if (dextra < 0)
                return 0;
            uint32_t distance = distance_base[dsym] + (uint32_t)dextra;

            if (distance > *out_pos)
                return 0;
            if (*out_pos + length > out_max)
                return 0;

            for (uint32_t i = 0; i < length; i++) {
                out[*out_pos] = out[*out_pos - distance];
                (*out_pos)++;
            }
        }
    }
}

static int inflate(bitstream_t* s, uint8_t* out, uint32_t out_max,
                   uint32_t* out_pos) {
    int final = 0;

    while (!final) {
        final = bs_bits(s, 1);
        if (final < 0)
            return 0;

        int type = bs_bits(s, 2);
        if (type < 0)
            return 0;

        if (type == 0) {
            /* Stored block: discard the rest of the current byte. */
            s->bitbuf = 0;
            s->bitcnt = 0;

            int len_lo = bs_byte(s);
            int len_hi = bs_byte(s);
            int nlen_lo = bs_byte(s);
            int nlen_hi = bs_byte(s);

            if (len_lo < 0 || len_hi < 0 || nlen_lo < 0 || nlen_hi < 0)
                return 0;

            uint32_t len = (uint32_t)len_lo | ((uint32_t)len_hi << 8);
            uint32_t nlen = (uint32_t)nlen_lo | ((uint32_t)nlen_hi << 8);

            if ((len ^ 0xFFFFu) != nlen)
                return 0;
            if (*out_pos + len > out_max)
                return 0;

            for (uint32_t i = 0; i < len; i++) {
                int b = bs_byte(s);
                if (b < 0)
                    return 0;
                out[(*out_pos)++] = (uint8_t)b;
            }
        } else if (type == 1 || type == 2) {
            huffman_t lit;
            huffman_t dist;

            if (type == 1) {
                uint8_t ll[288];
                uint8_t dd[30];

                for (int i = 0; i < 144; i++) ll[i] = 8;
                for (int i = 144; i < 256; i++) ll[i] = 9;
                for (int i = 256; i < 280; i++) ll[i] = 7;
                for (int i = 280; i < 288; i++) ll[i] = 8;
                for (int i = 0; i < 30; i++) dd[i] = 5;

                if (!huff_build(&lit, ll, 288) || !huff_build(&dist, dd, 30))
                    return 0;
            } else {
                int hlit = bs_bits(s, 5);
                int hdist = bs_bits(s, 5);
                int hclen = bs_bits(s, 4);

                if (hlit < 0 || hdist < 0 || hclen < 0)
                    return 0;

                hlit += 257;
                hdist += 1;
                hclen += 4;

                static const uint8_t order[19] = {
                    16, 17, 18, 0, 8, 7, 9, 6, 10, 5,
                    11, 4, 12, 3, 13, 2, 14, 1, 15
                };

                uint8_t cl[19];
                for (int i = 0; i < 19; i++)
                    cl[i] = 0;

                for (int i = 0; i < hclen; i++) {
                    int v = bs_bits(s, 3);
                    if (v < 0)
                        return 0;
                    cl[order[i]] = (uint8_t)v;
                }

                huffman_t clh;
                if (!huff_build(&clh, cl, 19))
                    return 0;

                uint8_t lengths[320];
                int n = 0;

                while (n < hlit + hdist) {
                    int sym = huff_decode(s, &clh);
                    if (sym < 0)
                        return 0;

                    if (sym < 16) {
                        lengths[n++] = (uint8_t)sym;
                    } else if (sym == 16) {
                        if (n == 0)
                            return 0;
                        int r = bs_bits(s, 2);
                        if (r < 0)
                            return 0;
                        uint8_t prev = lengths[n - 1];
                        for (int k = 0; k < 3 + r && n < hlit + hdist; k++)
                            lengths[n++] = prev;
                    } else if (sym == 17) {
                        int r = bs_bits(s, 3);
                        if (r < 0)
                            return 0;
                        for (int k = 0; k < 3 + r && n < hlit + hdist; k++)
                            lengths[n++] = 0;
                    } else {
                        int r = bs_bits(s, 7);
                        if (r < 0)
                            return 0;
                        for (int k = 0; k < 11 + r && n < hlit + hdist; k++)
                            lengths[n++] = 0;
                    }
                }

                if (lengths[256] == 0)
                    return 0;

                if (!huff_build(&lit, lengths, hlit))
                    return 0;
                if (!huff_build(&dist, lengths + hlit, hdist))
                    return 0;
            }

            if (!inflate_codes(s, &lit, &dist, out, out_max, out_pos))
                return 0;
        } else {
            return 0;               /* reserved block type */
        }
    }

    return 1;
}

/* ---- Row filters ---- */

static int paeth_predict(int a, int b, int c) {
    int p = a + b - c;
    int pa = p > a ? p - a : a - p;
    int pb = p > b ? p - b : b - p;
    int pc = p > c ? p - c : c - p;

    if (pa <= pb && pa <= pc)
        return a;
    if (pb <= pc)
        return b;
    return c;
}

/* ---- Public ---- */

const uint32_t* png_decode(const uint8_t* data, uint32_t size,
                           uint32_t* out_width, uint32_t* out_height) {
    static const uint8_t signature[8] = {
        0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'
    };

    if (size < 8)
        return 0;

    for (int i = 0; i < 8; i++)
        if (data[i] != signature[i])
            return 0;

    uint32_t width = 0;
    uint32_t height = 0;
    int color_type = -1;
    int bit_depth = 0;

    uint8_t palette[256 * 3];
    int palette_len = 0;

    const uint8_t* idat[PNG_MAX_IDAT];
    uint32_t idat_len[PNG_MAX_IDAT];
    int idat_count = 0;

    uint32_t off = 8;
    while (off + 12 <= size) {
        uint32_t len = rd32be(data + off);
        const uint8_t* type = data + off + 4;
        const uint8_t* chunk = data + off + 8;

        if (len > size - off - 12)
            return 0;

        if (type[0] == 'I' && type[1] == 'H' && type[2] == 'D' && type[3] == 'R') {
            if (len < 13)
                return 0;
            width = rd32be(chunk);
            height = rd32be(chunk + 4);
            bit_depth = chunk[8];
            color_type = chunk[9];
            if (chunk[10] != 0 || chunk[11] != 0)
                return 0;           /* compression / filter method */
            if (chunk[12] != 0)
                return 0;           /* interlaced */
        } else if (type[0] == 'P' && type[1] == 'L' && type[2] == 'T' && type[3] == 'E') {
            palette_len = (int)(len / 3);
            if (palette_len > 256)
                palette_len = 256;
            for (int i = 0; i < palette_len * 3; i++)
                palette[i] = chunk[i];
        } else if (type[0] == 'I' && type[1] == 'D' && type[2] == 'A' && type[3] == 'T') {
            if (idat_count < PNG_MAX_IDAT) {
                idat[idat_count] = chunk;
                idat_len[idat_count] = len;
                idat_count++;
            }
        } else if (type[0] == 'I' && type[1] == 'E' && type[2] == 'N' && type[3] == 'D') {
            break;
        }

        off += 12 + len;
    }

    if (width == 0 || height == 0 || idat_count == 0)
        return 0;
    if (bit_depth != 8)
        return 0;
    if (width > 0xFFFFu || height > 0xFFFFu)
        return 0;
    if (width * height > PNG_MAX_PIXELS)
        return 0;

    int channels;
    switch (color_type) {
        case 0: channels = 1; break;
        case 2: channels = 3; break;
        case 3: channels = 1; break;
        case 4: channels = 2; break;
        case 6: channels = 4; break;
        default: return 0;
    }

    if (color_type == 3 && palette_len == 0)
        return 0;

    uint32_t bpp = (uint32_t)channels;
    uint32_t stride = width * bpp;
    uint32_t expected = height * (stride + 1);

    if (expected > sizeof(png_filtered))
        return 0;

    /* zlib wrapper: CMF, FLG, then the DEFLATE stream. */
    bitstream_t s;
    s.count = idat_count;
    s.idx = 0;
    s.pos = 0;
    s.bitbuf = 0;
    s.bitcnt = 0;
    for (int i = 0; i < idat_count; i++) {
        s.data[i] = idat[i];
        s.len[i] = idat_len[i];
    }

    int cmf = bs_byte(&s);
    int flg = bs_byte(&s);
    if (cmf < 0 || flg < 0)
        return 0;
    if ((cmf & 0x0F) != 8)
        return 0;
    if (((cmf << 8) + flg) % 31 != 0)
        return 0;

    uint32_t out_pos = 0;
    if (!inflate(&s, png_filtered, expected, &out_pos))
        return 0;
    if (out_pos < expected)
        return 0;

    /* Unfilter each row in place, then expand to ARGB. */
    uint32_t pos = 0;
    const uint8_t* prev = 0;

    for (uint32_t y = 0; y < height; y++) {
        uint8_t filter = png_filtered[pos];
        uint8_t* row = png_filtered + pos + 1;

        for (uint32_t i = 0; i < stride; i++) {
            uint8_t a = (i >= bpp) ? row[i - bpp] : 0;
            uint8_t b = prev ? prev[i] : 0;
            uint8_t c = (prev && i >= bpp) ? prev[i - bpp] : 0;

            switch (filter) {
                case 0: break;
                case 1: row[i] = (uint8_t)(row[i] + a); break;
                case 2: row[i] = (uint8_t)(row[i] + b); break;
                case 3: row[i] = (uint8_t)(row[i] + ((a + b) >> 1)); break;
                case 4: row[i] = (uint8_t)(row[i] + paeth_predict(a, b, c)); break;
                default: return 0;
            }
        }

        uint32_t* out = png_pixels + y * width;

        for (uint32_t x = 0; x < width; x++) {
            const uint8_t* px = row + x * bpp;
            uint32_t r, g, b, a = 0xFF;

            switch (color_type) {
                case 0:
                    r = g = b = px[0];
                    break;
                case 2:
                    r = px[0]; g = px[1]; b = px[2];
                    break;
                case 3: {
                    int idx = px[0];
                    if (idx >= palette_len)
                        idx = 0;
                    r = palette[idx * 3];
                    g = palette[idx * 3 + 1];
                    b = palette[idx * 3 + 2];
                    break;
                }
                case 4:
                    r = g = b = px[0];
                    a = px[1];
                    break;
                default:
                    r = px[0]; g = px[1]; b = px[2]; a = px[3];
                    break;
            }

            out[x] = (a << 24) | (r << 16) | (g << 8) | b;
        }

        prev = row;
        pos += stride + 1;
    }

    if (out_width) *out_width = width;
    if (out_height) *out_height = height;

    return png_pixels;
}
