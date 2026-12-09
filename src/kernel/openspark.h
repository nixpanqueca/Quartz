/* Cubic System Software - OpenSpark (Quartz firmware screen) */
/* Tela de boot em modo gráfico: fundo branco, texto preto, fonte 8x8. */

#ifndef OPENSPARK_H
#define OPENSPARK_H

#include <stdint.h>

/* Entra no OpenSpark usando o framebuffer entregue por GRUB.
 * mb_info_addr: endereço da multiboot_info_t. */
void openspark_main(uint32_t mb_info_addr);

/* Impressora de linhas estilo modo BIOS: cursor em células 8x8, '\n' desce
 * linha, quebra automática na borda e scroll quando a tela enche. */
void spk_clear(void);
void spk_goto(uint32_t col, uint32_t row);
void spk_print(const char* text);
void spk_print_u32(uint32_t value);

#endif
