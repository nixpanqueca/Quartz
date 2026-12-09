/* Cubic System Software - PNG decoder */

#ifndef PNG_H
#define PNG_H

#include <stdint.h>

/* Largest image the decoder accepts, in pixels. Sized for the 3200x2000
 * wallpaper; the static buffers grow with it (about 8 bytes per pixel). */
#define PNG_MAX_PIXELS (3200u * 2000u)

/* Decodes an 8-bit, non-interlaced PNG (colour types 0/2/3/4/6).
 * Returns a pointer to an internal 0xAARRGGBB buffer, or 0 on failure.
 * The buffer is reused by the next call, so copy it if you need it later. */
const uint32_t* png_decode(const uint8_t* data, uint32_t size,
                          uint32_t* out_width, uint32_t* out_height);

/* Reads width/height from the IHDR chunk without decoding the image.
 * Returns 1 if the data starts with a valid PNG signature. */
int png_peek_size(const uint8_t* data, uint32_t size,
                  uint32_t* out_width, uint32_t* out_height);

#endif
