/* Cubic System Software - Framebuffer Font (8x8 embedded) */
/* Renderiza texto diretamente no framebuffer. Sem libc. */

#ifndef FB_FONT_H
#define FB_FONT_H

#include <stdint.h>

/* Cor usada por fb_text (0x00RRGGBB). Padrão: preto. */
void fb_text_color(uint32_t color);

/* A única primitiva de texto do sistema: desenha `text` no pixel (x, y).
 * Com uma fonte TrueType carregada (fb_font_load_ttf), desenha com ela
 * (proporcional, anti-aliased); senão, usa a fonte embutida 8x8. */
void fb_text(uint32_t x, uint32_t y, const char* text);

/* Loads a TrueType font and makes fb_text use it at the given pixel size.
 * Returns 1 on success; on failure fb_text keeps the built-in 8x8 font. */
int fb_font_load_ttf(const char* path, uint32_t pixel_size);

#endif
