/* Cubic System Software - TrueType font rendering */

#ifndef TTF_H
#define TTF_H

#include <stdint.h>

/* Loads a TrueType font from a GRUB module ("/system/Fonts/default.ttf").
 * Returns 1 on success. The file data stays in place (modules are loaded by
 * GRUB for the whole session), so only pointers are kept. */
int ttf_load(const char* path);

int ttf_loaded(void);

/* Pixel width of a UTF-8 string at the given em size, without drawing it. */
uint32_t ttf_text_width(const char* text, uint32_t pixel_size);

/* Draws a UTF-8 string with its top at y, anti-aliased over what's already
 * on screen. x/y are in pixels; pixel_size is the em size in pixels. */
void ttf_draw_text(uint32_t x, uint32_t y, const char* text,
                   uint32_t pixel_size, uint32_t color);

#endif
