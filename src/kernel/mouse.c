/* Cubic System Software - PS/2 Mouse */
/* Standard 3-byte PS/2 packets on IRQ12, plus the classic Macintosh System 6
 * arrow cursor (16x16, black outline, white fill) drawn straight into the
 * framebuffer with a save/restore of the background under it. */

#include "mouse.h"
#include "framebuffer.h"
#include "io.h"

#define PS2_DATA     0x60
#define PS2_STATUS   0x64
#define PS2_COMMAND  0x64

#define STATUS_OUTPUT_FULL 0x01
#define STATUS_INPUT_FULL  0x02
#define STATUS_AUX_DATA    0x20

static mouse_state_t mouse;
static volatile int  mouse_dirty = 1;

/* ---- 8042 access with bounded waits ---- */

static void ps2_wait_write(void) {
    int spin = 100000;
    while (spin-- > 0 && (inb(PS2_STATUS) & STATUS_INPUT_FULL))
        ;
}

static void ps2_wait_read(void) {
    int spin = 100000;
    while (spin-- > 0 && !(inb(PS2_STATUS) & STATUS_OUTPUT_FULL))
        ;
}

static void mouse_write(uint8_t value) {
    ps2_wait_write();
    outb(PS2_COMMAND, 0xD4);       /* next byte goes to the auxiliary device */
    ps2_wait_write();
    outb(PS2_DATA, value);
}

static uint8_t mouse_read(void) {
    ps2_wait_read();
    return inb(PS2_DATA);
}

/* ---- Init ---- */

void mouse_init(void) {
    /* Enable the auxiliary device. */
    ps2_wait_write();
    outb(PS2_COMMAND, 0xA8);

    /* Controller config: enable IRQ12 and the mouse clock. */
    ps2_wait_write();
    outb(PS2_COMMAND, 0x20);
    uint8_t config = mouse_read();
    config |= 0x02;              /* IRQ12 on */
    config &= (uint8_t)~0x20;     /* mouse clock enabled */
    ps2_wait_write();
    outb(PS2_COMMAND, 0x60);
    ps2_wait_write();
    outb(PS2_DATA, config);

    /* Mouse: defaults, then data reporting on. ACKs are polled here, while
     * IRQ12 is still masked. */
    mouse_write(0xF6);
    (void)mouse_read();
    mouse_write(0xF4);
    (void)mouse_read();

    mouse.x = 100;
    mouse.y = 100;
    mouse.buttons = 0;
    mouse_dirty = 1;

    /* Drain whatever the controller left in the output buffer (command
     * ACKs), so the first IRQ12 byte is a real packet byte. */
    while (inb(PS2_STATUS) & STATUS_OUTPUT_FULL)
        (void)inb(PS2_DATA);

    /* Unmask IRQ12 on the slave PIC (the cascade line is unmasked by
     * interrupt_init). */
    outb(0xA1, (uint8_t)(inb(0xA1) & ~0x10u));
}

/* ---- IRQ12: packet assembly ---- */

void mouse_irq(void) {
    static uint8_t packet[3];
    static int index = 0;

    uint8_t data = inb(PS2_DATA);

    /* The first byte always has bit 3 set: use it to resync. */
    if (index == 0 && !(data & 0x08))
        return;

    packet[index++] = data;

    if (index < 3)
        return;
    index = 0;

    uint8_t flags = packet[0];

    if (flags & 0xC0)             /* x or y overflow */
        return;

    int32_t dx = (int32_t)packet[1];
    int32_t dy = (int32_t)packet[2];

    if (flags & 0x10) dx -= 256;  /* x sign */
    if (flags & 0x20) dy -= 256;  /* y sign */

    mouse.x += dx;
    mouse.y -= dy;               /* PS/2 y grows up, the screen grows down */

    int32_t max_x = (fb_width > 16) ? (int32_t)(fb_width - 16) : 0;
    int32_t max_y = (fb_height > 16) ? (int32_t)(fb_height - 16) : 0;

    if (mouse.x < 0) mouse.x = 0;
    if (mouse.y < 0) mouse.y = 0;
    if (mouse.x > max_x) mouse.x = max_x;
    if (mouse.y > max_y) mouse.y = max_y;

    mouse.buttons = (uint8_t)(flags & 0x07);
    mouse_dirty = 1;
}

void mouse_get_state(mouse_state_t* state) {
    if (!state)
        return;

    state->x = mouse.x;
    state->y = mouse.y;
    state->buttons = mouse.buttons;
}

/* ---- Macintosh System 6 cursor ---- */
/* 'X' = black, 'W' = white, '.' = transparent (the screen shows through). */

#define CURSOR_SIZE 16

static const char* const mac_cursor[CURSOR_SIZE] = {
    "X...............",
    "XX..............",
    "XWX.............",
    "XWWX............",
    "XWWWX...........",
    "XWWWWX..........",
    "XWWWWWX.........",
    "XWWWWWWX........",
    "XWWWWWWWX.......",
    "XWWWWWWWWX......",
    "XWWWWWWWWWX.....",
    "XWWWWWXXXXX.....",
    "XWWXWWX.........",
    "XWX.XWWX........",
    "XX..XWWX........",
    "X....XX........."
};

static uint32_t cursor_bg[CURSOR_SIZE][CURSOR_SIZE];
static int      cursor_saved = 0;
static uint32_t cursor_x = 0;
static uint32_t cursor_y = 0;

static void cursor_restore(void) {
    if (!cursor_saved)
        return;

    for (int y = 0; y < CURSOR_SIZE; y++)
        for (int x = 0; x < CURSOR_SIZE; x++)
            fb_putpixel(cursor_x + (uint32_t)x, cursor_y + (uint32_t)y,
                        cursor_bg[y][x]);

    cursor_saved = 0;
}

static void cursor_draw(void) {
    if (!fb_buffer)
        return;

    cursor_x = (uint32_t)mouse.x;
    cursor_y = (uint32_t)mouse.y;

    for (int y = 0; y < CURSOR_SIZE; y++) {
        for (int x = 0; x < CURSOR_SIZE; x++) {
            uint32_t px = cursor_x + (uint32_t)x;
            uint32_t py = cursor_y + (uint32_t)y;

            cursor_bg[y][x] = fb_getpixel(px, py);

            char c = mac_cursor[y][x];

            if (c == 'X')
                fb_putpixel(px, py, 0x000000u);
            else if (c == 'W')
                fb_putpixel(px, py, 0xFFFFFFu);
        }
    }

    cursor_saved = 1;
}

void mouse_cursor_update(void) {
    if (!fb_buffer)
        return;

    if (cursor_saved &&
        cursor_x == (uint32_t)mouse.x && cursor_y == (uint32_t)mouse.y)
        return;

    cursor_restore();
    cursor_draw();
    mouse_dirty = 0;
}

void mouse_cursor_invalidate(void) {
    cursor_saved = 0;
    mouse_dirty = 1;
}
