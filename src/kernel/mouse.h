/* Cubic System Software - PS/2 Mouse */

#ifndef MOUSE_H
#define MOUSE_H

#include <stdint.h>

#define MOUSE_BUTTON_LEFT   0x01
#define MOUSE_BUTTON_RIGHT  0x02
#define MOUSE_BUTTON_MIDDLE 0x04

typedef struct {
    int32_t x;
    int32_t y;
    uint8_t buttons;
} mouse_state_t;

/* Enables the auxiliary (mouse) port, IRQ12 and data reporting. */
void mouse_init(void);

/* Called from the IRQ12 stub: reads one byte and assembles packets. */
void mouse_irq(void);

/* Copies the current position and button state. */
void mouse_get_state(mouse_state_t* state);

/* Restores the background under the cursor and redraws it at the current
 * position if it moved. Call it from the main loop, never from the IRQ. */
void mouse_cursor_update(void);

/* Forgets the saved background. Call it after redrawing the screen, so the
 * cursor does not paint stale pixels back over the new content. */
void mouse_cursor_invalidate(void);

#endif
