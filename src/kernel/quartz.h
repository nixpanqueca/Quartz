/* Cubic System Software - Quartz Kernel */

#ifndef QUARTZ_H
#define QUARTZ_H

#include <stdint.h>

#define QUARTZ_NAME        "Quartz"
#define QUARTZ_VERSION     "0.3.0"
#define QUARTZ_BUILD_DATE  __DATE__
#define QUARTZ_BUILD_TIME  __TIME__

void quartz_main(uint32_t mb_magic, uint32_t mb_info_addr);

/* Halts the system with a message on screen. Never returns. */
__attribute__((noreturn))
void kernel_panic(const char* reason, uint32_t code);

#endif
