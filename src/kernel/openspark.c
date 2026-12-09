/* Cubic System Software - OpenSpark (Quartz firmware screen) */
/* Tela de boot em modo gráfico: fundo branco, texto preto, fonte 8x8. */

#include "openspark.h"
#include "framebuffer.h"
#include "fb_font.h"
#include "console.h"
#include "io.h"
#include "keyboard.h"
#include "mem.h"
#include "disk.h"
#include "mouse.h"
#include "prism.h"
#include "timer.h"

#define SPK_BG    0xFFFFFFu
#define SPK_FG    0x000000u
#define SPK_CELL  8u

static uint32_t spk_col = 0;
static uint32_t spk_row = 0;

static uint32_t spk_cols(void) { return fb_width / SPK_CELL; }
static uint32_t spk_rows(void) { return fb_height / SPK_CELL; }

/* ---- TTY de linhas (estilo modo BIOS) ---- */

void spk_clear(void) {
    fb_drawrect(0, 0, fb_width, fb_height, SPK_BG);
    spk_col = 0;
    spk_row = 0;
}

void spk_goto(uint32_t col, uint32_t row) {
    spk_col = col;
    spk_row = row;
}

/* Sobe todas as linhas uma célula e apaga a última. */
static void spk_scroll(void) {
    if (fb_bpp != 32) {
        /* Sem caminho rápido de cópia: recomeça a tela. */
        spk_clear();
        return;
    }

    uint32_t stride = fb_pitch / 4;
    uint32_t* p = (uint32_t*)fb_buffer;

    for (uint32_t y = 0; y < fb_height - SPK_CELL; y++)
        for (uint32_t x = 0; x < fb_width; x++)
            p[y * stride + x] = p[(y + SPK_CELL) * stride + x];

    for (uint32_t y = fb_height - SPK_CELL; y < fb_height; y++)
        for (uint32_t x = 0; x < fb_width; x++)
            p[y * stride + x] = SPK_BG;
}

static void spk_newline(void) {
    spk_col = 0;
    spk_row++;

    if (spk_row >= spk_rows()) {
        spk_scroll();
        spk_row = spk_rows() - 1;
    }
}

void spk_print(const char* text) {
    uint32_t cols = spk_cols();

    if (cols == 0 || spk_rows() == 0)
        return;

    fb_text_color(SPK_FG);

    for (; *text; text++) {
        char c = *text;

        if (c == '\n') {
            spk_newline();
        } else if (c == '\r') {
            spk_col = 0;
        } else if (c == '\t') {
            spk_col = (spk_col + 8u) & ~7u;
            if (spk_col >= cols)
                spk_newline();
        } else if ((uint8_t)c >= 0x20) {
            if (spk_col >= cols)
                spk_newline();

            char buf[2] = { c, '\0' };
            fb_text(spk_col * SPK_CELL, spk_row * SPK_CELL, buf);
            spk_col++;
        }
    }
}

void spk_print_u32(uint32_t value) {
    char buf[11];
    int len = 0;

    if (value == 0) {
        buf[len++] = '0';
    } else {
        while (value > 0) {
            buf[len++] = (char)('0' + (value % 10u));
            value /= 10u;
        }
    }

    for (int i = 0; i < len / 2; i++) {
        char t = buf[i];
        buf[i] = buf[len - 1 - i];
        buf[len - 1 - i] = t;
    }
    buf[len] = '\0';

    spk_print(buf);
}

/* ---- Telas ---- */

static void draw_header(void) {
    spk_print("\n\n\n\n\n");
    spk_print("  OpenSpark\n");
    spk_print("  Quartz System Firmware\n");
    spk_print("  v0.1.0\n");

    spk_print("  framebuffer ");
    spk_print_u32(fb_width);
    spk_print("x");
    spk_print_u32(fb_height);
    spk_print("x");
    spk_print_u32(fb_bpp);
    spk_print("\n\n");
}

static void draw_menu(void) {
    spk_print("  [1] Boot Quartz Kernel\n");
    spk_print("  [2] System Information\n");
    spk_print("  [3] Reboot\n\n");
    spk_print("  Select an option...\n");
}

static void draw_info(void) {
    spk_clear();
    draw_header();

    spk_print("  Memory available: ");
    spk_print_u32(mem_available_kb());
    spk_print(" KB\n");

    spk_print("  Disk count: ");
    spk_print_u32((uint32_t)disk_count());
    spk_print("\n\n  Press ESC to return...\n");
}

static void openspark_loop(void) {
    int showing_info = 0;

    draw_header();
    draw_menu();

    for (;;) {
        mouse_cursor_update();

        keyboard_event_t event;

        if (!keyboard_get_event(&event)) {
            __asm__ __volatile__("sti; hlt");
            continue;
        }

        if (event.flags & KBD_FLAG_CTRL)
            continue;

        if (event.code == KEY_ESCAPE) {
            if (showing_info) {
                showing_info = 0;
                spk_clear();
                draw_header();
                draw_menu();
                mouse_cursor_invalidate();
            }
            continue;
        }

        if (showing_info)
            continue;

        if (event.code == '1') {
            /* Boot kernel: sai do OpenSpark e entra no shell (texto) */
            return;
        } else if (event.code == '2') {
            showing_info = 1;
            draw_info();
            mouse_cursor_invalidate();
        } else if (event.code == '3') {
            console_write("reboot: pulsing the 8042 reset line\n");
            for (volatile int i = 0; i < 1000000; i++)
                __asm__ __volatile__("nop");
            outb(0x64, 0xFE);
            for (;;)
                __asm__ __volatile__("hlt");
        }
    }
}

/* Quantos ticks (100 Hz) o chord de boot fica escutando. */
#define SPK_CHORD_TICKS 200

/* Escuta o teclado por uma janela curta e diz se Alt+O+S foi pressionado.
 * O que for digitado na janela é descartado de qualquer forma. */
static int boot_menu_requested(void) {
    int saw_o = 0;
    int saw_s = 0;
    int32_t deadline = (int32_t)(timer_ticks() + SPK_CHORD_TICKS);

    /* Teclas de antes do OpenSpark não podem abrir o menu por acidente. */
    keyboard_flush();

    while ((int32_t)(timer_ticks() - deadline) < 0) {
        keyboard_event_t event;

        while (keyboard_get_event(&event)) {
            if (!(event.flags & KBD_FLAG_ALT))
                continue;

            if (event.code == 'o') saw_o = 1;
            if (event.code == 's') saw_s = 1;
        }

        if (saw_o && saw_s)
            return 1;

        timer_sleep(10);
    }

    return 0;
}

void openspark_main(uint32_t mb_info_addr) {
    fb_init(mb_info_addr);

    if (!fb_buffer) {
        console_write("OpenSpark: framebuffer unavailable, returning to text mode\n");
        return;
    }

    spk_clear();
    draw_header();
    spk_print("  booting...\n");

    /* O menu fica escondido a menos que Alt+O+S seja pressionado durante o
     * boot. Sem o chord, o boot segue direto para o kernel. */
    if (boot_menu_requested()) {
        spk_clear();
        openspark_loop();
    }

    /* Sem menu (ou depois de "Boot Quartz Kernel"), o boot continua. */
}
