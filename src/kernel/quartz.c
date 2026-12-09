/* Cubic System Software - Quartz Kernel */

#include "quartz.h"
#include "console.h"
#include "disk.h"
#include "framebuffer.h"
#include "fs.h"
#include "interrupt.h"
#include "keyboard.h"
#include "mem.h"
#include "mouse.h"
#include "multiboot.h"
#include "openspark.h"
#include "rtc.h"
#include "timer.h"
#include "prism.h"

/* Writes "0xXXXXXXXX" into out (11 bytes including the terminator). */
static void hex32(uint32_t value, char* out) {
    static const char digits[] = "0123456789abcdef";

    out[0] = '0';
    out[1] = 'x';
    for (int i = 0; i < 8; i++)
        out[2 + i] = digits[(value >> (28 - i * 4)) & 0xF];
    out[10] = '\0';
}

__attribute__((noreturn))
void kernel_panic(const char* reason, uint32_t code) {
    char codebuf[11];
    hex32(code, codebuf);

    /* The text console reaches the VGA buffer and the serial mirror. In a
     * graphics mode the VGA buffer is not visible, but the serial log is. */
    console_set_color(C_LIGHTRED, C_BLACK);
    console_write("\nQUARTZ KERNEL PANIC\n");
    console_write("reason: ");
    console_write(reason ? reason : "unknown");
    console_putc('\n');
    console_printf("code : %s\n", codebuf);

    /* Without a real-mode bridge there is no way back to text mode from a
     * graphics mode, so just blank the screen if the framebuffer is active. */
    if (fb_buffer)
        fb_fill(0x000000u);

    __asm__ __volatile__("cli");

    for (;;)
        __asm__ __volatile__("hlt");
}

void quartz_main(uint32_t mb_magic, uint32_t mb_info_addr) {
    console_init();

    console_printf("%s %s - a text mode kernel\n", QUARTZ_NAME, QUARTZ_VERSION);
    console_printf("built %s %s\n", QUARTZ_BUILD_DATE, QUARTZ_BUILD_TIME);

    if (mb_magic != MULTIBOOT_MAGIC)
        kernel_panic("bad multiboot magic", mb_magic);
    if (mb_info_addr == 0)
        kernel_panic("null multiboot info pointer", 0);

    mem_init(mb_info_addr);

    const multiboot_info_t* mb = (const multiboot_info_t*)(uintptr_t)mb_info_addr;
    if (mb->flags & MB_MEMINFO)
        console_printf("[boot] %u KB total, %u MB usable\n",
                       mem_total_kb(), mem_available_mb());

    fs_init(mb_info_addr);
    disk_init();
    rtc_init();
    interrupt_init();
    timer_init();
    keyboard_init();
    mouse_init();

    interrupts_enable();

    console_printf("[boot] timer at %u Hz, keyboard live\n", (uint32_t)TIMER_HZ);

    /* Boot direto no OpenSpark (framebuffer gráfico). Pula o shell de texto. */
    openspark_main(mb_info_addr);

    /* Nada de shell: em modo gráfico o console de texto VGA fica invisível,
     * então abrir o shell só deixaria a tela congelada sem mostrar nada.
     * Fica uma tela preta na resolução concedida e o sistema em repouso.
     * O shell continua em src/kernel/shell.c para quando houver um console
     * gráfico que o desenhe no framebuffer. */
    fb_clear();
    mouse_cursor_invalidate();
    prism_init();

    /* Keep the cursor alive and responsive from here on. */
    for (;;) {
        mouse_cursor_update();
        /* prism_update(); */
        __asm__ __volatile__("hlt");
    }
}
