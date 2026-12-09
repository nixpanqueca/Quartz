/* Cubic System Software - Prism interface */
/* Your own UI layer. Both functions are empty on purpose: write your code in
 * them. Everything below is already wired up:
 *   - prism.o is built and linked by the Makefile;
 *   - openspark_main() calls prism_init() and bootanim() after fb_init();
 *   - the framebuffer is active, so fb_* and fb_text() can draw directly. */

#include "prism.h"
#include "console.h"
#include "fb_font.h"
#include "framebuffer.h"
#include "quartz.h"
#include "timer.h"

#define PRISM_WALLPAPER "/system/Backgrounds/placeholder1.png"

void prism_background(void) {
    uint32_t img_w = 0;
    uint32_t img_h = 0;

    if (!fb_image_size(PRISM_WALLPAPER, &img_w, &img_h)) {
        console_write("prism: wallpaper not found: ");
        console_write(PRISM_WALLPAPER);
        console_putc('\n');

        /* Visible on screen, not just in the serial log. */
        fb_text_color(0x00FF0000u);
        fb_text(8, fb_height / 2, "wallpaper not found:");
        fb_text(8, fb_height / 2 + 16, PRISM_WALLPAPER);
        return;
    }

    if (img_w == 0 || img_h == 0 || fb_width == 0 || fb_height == 0)
        return;

    /* Cover, not fit: scale by the larger factor so one axis ends up
     * exactly the screen size and the other overflows (and is cropped,
     * centred). No black bars on any side, whichever axis overflows. */
    float fit_x = (float)fb_width / (float)img_w;
    float fit_y = (float)fb_height / (float)img_h;
    float scale = (fit_x > fit_y) ? fit_x : fit_y;

    int32_t draw_w = (int32_t)((float)img_w * scale + 0.5f);
    int32_t draw_h = (int32_t)((float)img_h * scale + 0.5f);

    /* Signed offsets: negative on the overflowing axis, so the crop is
     * centred instead of taken from one side only. */
    int32_t x = ((int32_t)fb_width - draw_w) / 2;
    int32_t y = ((int32_t)fb_height - draw_h) / 2;

    fb_draw_image(PRISM_WALLPAPER, x, y, scale, scale, 0);
}

void prism_init(void) {
    fb_font_load_ttf("/system/Fonts/Roboto-Light.ttf", 16);

    prism_background();

    fb_draw_image("/system/DE/BGbar.png", 0, fb_height-45, 1, 1, "bottombar");
    fb_alpha("bottombar", 0.8f);
    fb_draw_image("/system/DE/menuQuartz.png", 8, fb_height-45, 0.23f, 0.23f, "menu");

    /* Build fingerprint at the bottom: a stale ISO is then obvious in a
     * screenshot (version, compile date and compile time). */
    /* uint32_t y = (fb_height > 16) ? fb_height - 16 : 0;

    fb_text_color(0x00FFFF00u);
    fb_text(8, y, QUARTZ_VERSION);
    fb_text(56, y, QUARTZ_BUILD_DATE);
    fb_text(152, y, QUARTZ_BUILD_TIME); */
}

void prism_update(void) {
    fb_draw_image("/system/DE/BGmenubar.png", 0, 0, 1, 1, "menubar");
}

void bootanim(void) {
    /* TODO: boot animation, drawn straight into the framebuffer. */
}
