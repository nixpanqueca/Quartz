/* Cubic System Software - 8253/8254 Programmable Interval Timer */

#ifndef TIMER_H
#define TIMER_H

#include <stdint.h>

#define TIMER_HZ 100u            /* 10ms tick */

/* Called by the IRQ0 stub: increments the tick counter. */
void timer_tick(void);

void timer_init(void);

uint32_t timer_ticks(void);
uint32_t timer_ms(void);
uint32_t timer_seconds(void);

/* Blocks for roughly ms milliseconds. */
void timer_sleep(uint32_t ms);

#endif
