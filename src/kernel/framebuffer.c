/* Cubic System Software - Framebuffer (Multiboot VBE) */
/* O GRUB configura o modo gráfico (1280x720x32 pedido no header Multiboot) e
 * entrega o framebuffer na estrutura multiboot_info_t. O kernel usa o modo
 * concedido: não há troca de modo em tempo de execução, porque int 0x10 só
 * existe em modo real e o kernel roda em modo protegido. */

#include "framebuffer.h"
#include "console.h"
#include "fb_font.h"
#include "fs.h"
#include "multiboot.h"
#include "png.h"

/* ---- Estado global ---- */

uint8_t*  fb_buffer = 0;
uint32_t  fb_width  = 0;
uint32_t  fb_height = 0;
uint32_t  fb_pitch  = 0;
uint32_t  fb_bpp    = 0;

/* ---- Registro estático de imagens (para re-escala sem malloc) ---- */

typedef struct {
    int      used;
    char     id[32];
    char     path[128];
    int32_t  x, y;
    float    scale_x, scale_y;
    float    alpha;          /* opacidade multiplicativa, 0..1 (1 = opaco) */
    uint32_t img_w, img_h;   /* dimensões nativas da imagem BMP */
} fb_image_t;

static fb_image_t fb_images[FB_MAX_IMAGES];
static int fb_image_count = 0;

/* ---- Helpers de string (sem libc) ---- */

static int fb_str_equal(const char* a, const char* b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == *b;
}

static void fb_str_copy(char* dst, const char* src, int limit) {
    int i = 0;
    while (i < limit - 1 && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/* ---- Little-endian readers ---- */

static uint32_t read_le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t read_le16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

/* ---- Framebuffer public API ---- */

void fb_init(uint32_t mb_info_addr) {
    const multiboot_info_t* mb =
        (const multiboot_info_t*)(uintptr_t)mb_info_addr;

    fb_buffer = 0;
    fb_width  = 0;
    fb_height = 0;
    fb_pitch  = 0;
    fb_bpp    = 0;

    /* framebuffer_type: 0 = indexed, 1 = RGB, 2 = EGA text. */
    if ((mb->flags & MB_VIDEO) && mb->framebuffer_type == 1) {
        /* framebuffer_addr is 64 bits, but nothing here addresses above 4GB. */
        fb_buffer = (uint8_t*)(uintptr_t)(uint32_t)mb->framebuffer_addr;
        fb_width  = mb->framebuffer_width;
        fb_height = mb->framebuffer_height;
        fb_pitch  = mb->framebuffer_pitch;
        fb_bpp    = mb->framebuffer_bpp;

        if (!fb_buffer || fb_width == 0 || fb_height == 0 || fb_pitch == 0) {
            console_write("fb: invalid framebuffer info from GRUB\n");
            fb_buffer = 0;
        } else {
            console_printf("fb: %ux%ux%u at 0x%08x, pitch %u\n",
                           fb_width, fb_height, fb_bpp,
                           (uint32_t)(uintptr_t)fb_buffer, fb_pitch);
        }
    } else {
        console_write("fb: no usable video info from GRUB\n");
    }

    /* The mode is whatever GRUB set from the Multiboot header request
     * (1280x720x32) or the closest the machine supports. */
    if (fb_buffer &&
        (fb_width != FB_TARGET_WIDTH || fb_height != FB_TARGET_HEIGHT))
        console_printf("fb: wanted %ux%u, GRUB granted the nearest mode\n",
                       FB_TARGET_WIDTH, FB_TARGET_HEIGHT);

    fb_clear();
}

void fb_fill(uint32_t color) {
    if (!fb_buffer)
        return;

    /* Caminho rápido: 32 bpp com pitch linear. */
    if (fb_bpp == 32 && fb_pitch == fb_width * 4) {
        uint32_t total = fb_width * fb_height;
        uint32_t* p = (uint32_t*)fb_buffer;
        for (uint32_t i = 0; i < total; i++)
            p[i] = color;
        return;
    }

    for (uint32_t y = 0; y < fb_height; y++) {
        for (uint32_t x = 0; x < fb_width; x++)
            fb_putpixel(x, y, color);
    }
}

void fb_clear(void) {
    fb_fill(0x000000u);
}

void fb_putpixel(uint32_t x, uint32_t y, uint32_t color) {
    if (!fb_buffer)
        return;
    if (x >= fb_width || y >= fb_height)
        return;

    uint8_t* pixel = fb_buffer + y * fb_pitch + x * (fb_bpp / 8u);

    if (fb_bpp == 32) {
        *(uint32_t*)pixel = color;
    } else if (fb_bpp == 24) {
        pixel[0] = (uint8_t)(color & 0xFFu);         // Blue
        pixel[1] = (uint8_t)((color >> 8) & 0xFFu);  // Green
        pixel[2] = (uint8_t)((color >> 16) & 0xFFu); // Red
    }
}

uint32_t fb_getpixel(uint32_t x, uint32_t y) {
    if (!fb_buffer)
        return 0;
    if (x >= fb_width || y >= fb_height)
        return 0;

    uint8_t* pixel = fb_buffer + y * fb_pitch + x * (fb_bpp / 8u);

    if (fb_bpp == 32)
        return *(uint32_t*)pixel;
    if (fb_bpp == 24)
        return (uint32_t)pixel[0] | ((uint32_t)pixel[1] << 8) |
               ((uint32_t)pixel[2] << 16);

    return 0;
}

void fb_draw_rect(uint32_t x1, uint32_t y1, uint32_t x2, uint32_t y2,
                  uint32_t color) {
    if (!fb_buffer)
        return;

    /* Normalise inverted corners. */
    if (x2 < x1) { uint32_t t = x1; x1 = x2; x2 = t; }
    if (y2 < y1) { uint32_t t = y1; y1 = y2; y2 = t; }

    if (x1 >= fb_width || y1 >= fb_height)
        return;

    if (x2 >= fb_width)  x2 = fb_width - 1;
    if (y2 >= fb_height) y2 = fb_height - 1;

    /* Fast path: 32 bpp, write a whole row with 32-bit stores. */
    if (fb_bpp == 32) {
        for (uint32_t y = y1; y <= y2; y++) {
            uint32_t* row = (uint32_t*)(fb_buffer + y * fb_pitch) + x1;

            for (uint32_t x = x1; x <= x2; x++)
                *row++ = color;
        }
        return;
    }

    for (uint32_t y = y1; y <= y2; y++)
        for (uint32_t x = x1; x <= x2; x++)
            fb_putpixel(x, y, color);
}

void fb_drawrect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color) {
    if (w == 0 || h == 0)
        return;

    fb_draw_rect(x, y, x + w - 1, y + h - 1, color);
}

/* ---- Desenho interno de BMP (usado por draw_image e rescale) ---- */

static void fb_draw_bmp_data(const uint8_t* data, uint32_t size,
                             int32_t x, int32_t y,
                             float scale_x, float scale_y, float alpha,
                             uint32_t* out_img_w, uint32_t* out_img_h) {
    if (size < 54) {
        console_write("fb: file too small for BMP\n");
        if (out_img_w) *out_img_w = 0;
        if (out_img_h) *out_img_h = 0;
        return;
    }

    /* BMP signature */
    if (data[0] != 'B' || data[1] != 'M') {
        console_write("fb: not a BMP file\n");
        if (out_img_w) *out_img_w = 0;
        if (out_img_h) *out_img_h = 0;
        return;
    }

    uint32_t data_offset = read_le32(data + 10);
    uint32_t img_w = read_le32(data + 18);
    uint32_t img_h = read_le32(data + 22);
    uint16_t bpp = read_le16(data + 28);
    uint32_t compression = read_le32(data + 30);

    if (compression != 0) {
        console_write("fb: BMP compression not supported\n");
        if (out_img_w) *out_img_w = 0;
        if (out_img_h) *out_img_h = 0;
        return;
    }
    if (bpp != 24 && bpp != 32) {
        console_write("fb: BMP must be 24 or 32 bpp\n");
        if (out_img_w) *out_img_w = 0;
        if (out_img_h) *out_img_h = 0;
        return;
    }
    if (img_w == 0 || img_h == 0) {
        console_write("fb: invalid BMP dimensions\n");
        if (out_img_w) *out_img_w = 0;
        if (out_img_h) *out_img_h = 0;
        return;
    }

    if (out_img_w) *out_img_w = img_w;
    if (out_img_h) *out_img_h = img_h;

    /* Evita divisão por zero e escala mínima de 1 pixel de saída. */
    if (scale_x <= 0.0f) scale_x = 1.0f;
    if (scale_y <= 0.0f) scale_y = 1.0f;
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;

    /* Round, don't truncate: 3200 * (1280/3200 in float) must come back as
     * exactly 1280, not 1279 with a black line at the edge. */
    uint32_t draw_w = (uint32_t)((float)img_w * scale_x + 0.5f);
    uint32_t draw_h = (uint32_t)((float)img_h * scale_y + 0.5f);
    if (draw_w == 0) draw_w = 1;
    if (draw_h == 0) draw_h = 1;

    uint32_t row_bytes = ((img_w * bpp / 8u) + 3u) & ~3u;  /* alinhamento de 4 bytes */
    uint32_t pixel_bytes = bpp / 8u;

    /* BMP armazena de baixo para cima (linha 0 no final do arquivo),
     * a menos que a altura seja negativa (top-down). Aqui tratamos
     * como bottom-up e inverte o índice da linha. */
    for (uint32_t dy = 0; dy < draw_h; dy++) {
        /* Nearest-neighbor: mapeia destino -> origem */
        uint32_t sy = (uint32_t)((float)dy / scale_y);
        if (sy >= img_h)
            sy = img_h - 1;

        uint32_t src_row = img_h - 1 - sy;  /* inverte para bottom-up */
        uint32_t row_offset = data_offset + src_row * row_bytes;

        for (uint32_t dx = 0; dx < draw_w; dx++) {
            uint32_t sx = (uint32_t)((float)dx / scale_x);
            if (sx >= img_w)
                sx = img_w - 1;

            uint32_t pixel_offset = row_offset + sx * pixel_bytes;
            if (pixel_offset + pixel_bytes > size)
                continue;

            uint8_t b = data[pixel_offset];
            uint8_t g = data[pixel_offset + 1];
            uint8_t r = data[pixel_offset + 2];
            /* alpha ignorado em 32 bpp: trata como opaco */

            uint32_t color = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;

            int32_t px = x + (int32_t)dx;
            int32_t py = y + (int32_t)dy;
            if (px < 0 || py < 0 ||
                px >= (int32_t)fb_width || py >= (int32_t)fb_height)
                continue;

            if (alpha >= 1.0f) {
                fb_putpixel((uint32_t)px, (uint32_t)py, color);
            } else {
                /* BMP has no alpha channel: blend the whole pixel. */
                uint32_t a = (uint32_t)(255.0f * alpha);
                if (a == 0)
                    continue;

                uint32_t dst = fb_getpixel((uint32_t)px, (uint32_t)py);
                uint32_t rr = (r * a + ((dst >> 16) & 0xFFu) * (255u - a)) / 255u;
                uint32_t gg = (g * a + ((dst >> 8) & 0xFFu) * (255u - a)) / 255u;
                uint32_t bb = (b * a + (dst & 0xFFu) * (255u - a)) / 255u;
                fb_putpixel((uint32_t)px, (uint32_t)py, (rr << 16) | (gg << 8) | bb);
            }
        }
    }
}

/* ---- PNG (decoded by png.c) ---- */

static void fb_draw_png_data(const uint8_t* data, uint32_t size,
                             int32_t x, int32_t y,
                             float scale_x, float scale_y, float alpha,
                             uint32_t* out_img_w, uint32_t* out_img_h) {
    uint32_t img_w = 0, img_h = 0;
    const uint32_t* pixels = png_decode(data, size, &img_w, &img_h);

    if (!pixels) {
        console_write("fb: could not decode PNG\n");

        /* Center screen: the text console is invisible in graphics mode,
         * and a silent failure looks like a framebuffer bug. */
        fb_text_color(0x00FF0000u);
        fb_text(8, fb_height / 2, "could not decode PNG");

        if (out_img_w) *out_img_w = 0;
        if (out_img_h) *out_img_h = 0;
        return;
    }

    if (out_img_w) *out_img_w = img_w;
    if (out_img_h) *out_img_h = img_h;

    if (scale_x <= 0.0f) scale_x = 1.0f;
    if (scale_y <= 0.0f) scale_y = 1.0f;
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;

    /* Round, don't truncate (see fb_draw_bmp_data). */
    uint32_t draw_w = (uint32_t)((float)img_w * scale_x + 0.5f);
    uint32_t draw_h = (uint32_t)((float)img_h * scale_y + 0.5f);
    if (draw_w == 0) draw_w = 1;
    if (draw_h == 0) draw_h = 1;

    for (uint32_t dy = 0; dy < draw_h; dy++) {
        uint32_t sy = (uint32_t)((float)dy / scale_y);
        if (sy >= img_h) sy = img_h - 1;

        for (uint32_t dx = 0; dx < draw_w; dx++) {
            uint32_t sx = (uint32_t)((float)dx / scale_x);
            if (sx >= img_w) sx = img_w - 1;

            uint32_t src = pixels[sy * img_w + sx];
            uint32_t a = (uint32_t)(((src >> 24) & 0xFFu) * alpha);

            if (a == 0)
                continue;

            int32_t px = x + (int32_t)dx;
            int32_t py = y + (int32_t)dy;
            if (px < 0 || py < 0 ||
                px >= (int32_t)fb_width || py >= (int32_t)fb_height)
                continue;

            if (a == 0xFF) {
                fb_putpixel((uint32_t)px, (uint32_t)py, src & 0x00FFFFFFu);
            } else {
                /* Alpha blend over whatever is already on screen. */
                uint32_t dst = fb_getpixel((uint32_t)px, (uint32_t)py);
                uint32_t r = (((src >> 16) & 0xFFu) * a + ((dst >> 16) & 0xFFu) * (255u - a)) / 255u;
                uint32_t g = (((src >> 8) & 0xFFu) * a + ((dst >> 8) & 0xFFu) * (255u - a)) / 255u;
                uint32_t b = ((src & 0xFFu) * a + (dst & 0xFFu) * (255u - a)) / 255u;
                fb_putpixel((uint32_t)px, (uint32_t)py, (r << 16) | (g << 8) | b);
            }
        }
    }
}

int fb_image_size(const char* path, uint32_t* out_width, uint32_t* out_height) {
    if (out_width) *out_width = 0;
    if (out_height) *out_height = 0;

    const fs_file_t* file = fs_find(path);
    if (!file)
        return 0;

    const uint8_t* data = (const uint8_t*)(uintptr_t)file->mod_start;
    uint32_t size = fs_size(file);

    /* PNG: signature, then IHDR at offset 16 (big endian). */
    if (size >= 24 && data[0] == 0x89 && data[1] == 'P' &&
        data[2] == 'N' && data[3] == 'G') {
        uint32_t w = 0, h = 0;

        if (!png_peek_size(data, size, &w, &h))
            return 0;

        if (out_width) *out_width = w;
        if (out_height) *out_height = h;
        return 1;
    }

    /* BMP: header fields at 18 (width) and 22 (height, may be negative). */
    if (size >= 54 && data[0] == 'B' && data[1] == 'M') {
        uint32_t w = read_le32(data + 18);
        int32_t h = (int32_t)read_le32(data + 22);

        if (h < 0)
            h = -h;

        if (out_width) *out_width = w;
        if (out_height) *out_height = (uint32_t)h;
        return 1;
    }

    return 0;
}

/* Finds a module and draws it, picking the decoder from the file signature. */
static void fb_draw_file_internal(const char* path, int32_t x, int32_t y,
                                  float scale_x, float scale_y, float alpha,
                                  uint32_t* out_img_w, uint32_t* out_img_h) {
    if (out_img_w) *out_img_w = 0;
    if (out_img_h) *out_img_h = 0;

    if (!fb_buffer) {
        console_write("fb: framebuffer not initialized\n");
        return;
    }

    const fs_file_t* file = fs_find(path);
    if (!file) {
        console_write("fb: image not found: ");
        console_write((char*)path);
        console_putc('\n');

        fb_text_color(0x00FF0000u);
        fb_text(8, fb_height / 2, "image not found:");
        fb_text(8, fb_height / 2 + 16, path);
        return;
    }

    const uint8_t* data = (const uint8_t*)(uintptr_t)file->mod_start;
    uint32_t size = fs_size(file);

    if (size >= 4 && data[0] == 0x89 && data[1] == 'P' &&
        data[2] == 'N' && data[3] == 'G')
        fb_draw_png_data(data, size, x, y, scale_x, scale_y, alpha,
                         out_img_w, out_img_h);
    else
        fb_draw_bmp_data(data, size, x, y, scale_x, scale_y, alpha,
                         out_img_w, out_img_h);
}

/* ---- Registro de imagem ---- */

static int fb_find_image_index(const char* id) {
    if (!id) return -1;
    for (int i = 0; i < fb_image_count; i++) {
        if (fb_images[i].used && fb_str_equal(fb_images[i].id, id))
            return i;
    }
    return -1;
}

void fb_draw_image(const char* path, int32_t x, int32_t y,
                   float scale_x, float scale_y, const char* id) {
    uint32_t img_w = 0, img_h = 0;

    fb_draw_file_internal(path, x, y, scale_x, scale_y, 1.0f, &img_w, &img_h);

    /* Registra se um id foi fornecido. */
    if (id) {
        int idx = fb_find_image_index(id);

        if (idx < 0 && fb_image_count < FB_MAX_IMAGES) {
            idx = fb_image_count++;
        }

        if (idx >= 0) {
            fb_image_t* img = &fb_images[idx];
            img->used = 1;
            fb_str_copy(img->id, id, sizeof(img->id));
            fb_str_copy(img->path, path, sizeof(img->path));
            img->x = x;
            img->y = y;
            img->scale_x = scale_x;
            img->scale_y = scale_y;
            img->alpha = 1.0f;        /* a fresh draw starts opaque */
            img->img_w = img_w;
            img->img_h = img_h;
        }
    }
}

/* Clears the on-screen area a registered image occupies (clipped when the
 * image hangs off an edge). Shared by fb_rescale_image and fb_alpha. */
static void fb_clear_image_area(const fb_image_t* img) {
    int32_t old_dw = (int32_t)((float)img->img_w * img->scale_x + 0.5f);
    int32_t old_dh = (int32_t)((float)img->img_h * img->scale_y + 0.5f);
    int32_t cx1 = img->x < 0 ? 0 : img->x;
    int32_t cy1 = img->y < 0 ? 0 : img->y;
    int32_t cx2 = img->x + old_dw - 1;
    int32_t cy2 = img->y + old_dh - 1;

    if (cx2 >= (int32_t)fb_width)  cx2 = (int32_t)fb_width - 1;
    if (cy2 >= (int32_t)fb_height) cy2 = (int32_t)fb_height - 1;

    if (cx2 >= cx1 && cy2 >= cy1)
        fb_draw_rect((uint32_t)cx1, (uint32_t)cy1,
                     (uint32_t)cx2, (uint32_t)cy2, 0x000000u);
}

void fb_rescale_image(const char* id, float scale_x, float scale_y) {
    int idx = fb_find_image_index(id);
    if (idx < 0) {
        console_write("fb_rescale: image not found: ");
        console_write(id ? id : "(null)");
        console_putc('\n');
        return;
    }

    fb_image_t* img = &fb_images[idx];

    if (img->img_w == 0 || img->img_h == 0)
        return;

    if (scale_x <= 0.0f) scale_x = 1.0f;
    if (scale_y <= 0.0f) scale_y = 1.0f;

    /* Limpa a área ocupada pela imagem anterior (evita "fantasmas"). */
    fb_clear_image_area(img);

    /* Atualiza o registro e redesenha na mesma posição com a nova escala. */
    img->scale_x = scale_x;
    img->scale_y = scale_y;

    fb_draw_file_internal(img->path, img->x, img->y, scale_x, scale_y,
                          img->alpha, 0, 0);
}

void fb_alpha(const char* id, float alpha) {
    int idx = fb_find_image_index(id);

    if (idx < 0) {
        console_write("fb_alpha: image not found: ");
        console_write(id ? id : "(null)");
        console_putc('\n');
        return;
    }

    fb_image_t* img = &fb_images[idx];

    if (img->img_w == 0 || img->img_h == 0)
        return;

    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;

    img->alpha = alpha;

    /* Clear first, then redraw: blending over the previous render would
     * compound the old opacity into the new one. */
    fb_clear_image_area(img);
    fb_draw_file_internal(img->path, img->x, img->y, img->scale_x,
                          img->scale_y, img->alpha, 0, 0);
}
