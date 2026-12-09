/* Cubic System Software - Prism interface */
/* The UI layer. The bodies live in prism.c and are yours to write. */

#ifndef PRISM_H
#define PRISM_H

void prism_background(void);

/* Called once when the boot UI starts, right after the framebuffer is up. */
void prism_init(void);

/* Update function */
void prism_update(void);

/* Boot animation, runs before the OpenSpark menu is drawn. */
void bootanim(void);

#endif
