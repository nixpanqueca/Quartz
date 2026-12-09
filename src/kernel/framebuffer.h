/* Cubic System Software - Framebuffer (Multiboot VBE) */
/* O GRUB configura o modo gráfico (pedido no header Multiboot) e entrega o
 * endereço linear do framebuffer na estrutura multiboot_info_t.
 * Tudo aqui escreve diretamente na memória de vídeo. Não há libc, não há malloc. */

#ifndef FRAMEBUFFER_H
#define FRAMEBUFFER_H

#include <stdint.h>

/* Dimensões alvo (pedidas ao GRUB no header Multiboot). */
#define FB_TARGET_WIDTH  1280u
#define FB_TARGET_HEIGHT 720u

/* Número máximo de imagens registradas para re-escala posterior. */
#define FB_MAX_IMAGES 32

/* Estado global do framebuffer. Preenchido por fb_init(). */
extern uint8_t*  fb_buffer;   /* endereço linear do LFB */
extern uint32_t  fb_width;    /* largura real em pixels */
extern uint32_t  fb_height;   /* altura real em pixels */
extern uint32_t  fb_pitch;    /* bytes entre uma linha e a outra */
extern uint32_t  fb_bpp;      /* bits por pixel (24 ou 32) */

/* Lê o framebuffer entregue por GRUB em multiboot_info_t e limpa a tela de
 * preto. O GRUB tenta o modo pedido no header Multiboot (1280x720x32) e, se a
 * máquina não tiver exatamente esse, entrega o mais próximo que ela permitir:
 * fb_width/fb_height/fb_pitch/fb_bpp sempre refletem o modo real concedido.
 * Não faz nada (e avisa no console) se o GRUB não forneceu vídeo. */
void fb_init(uint32_t mb_info_addr);

/* Preenche a tela inteira com uma cor 0x00RRGGBB. */
void fb_fill(uint32_t color);

/* Limpa a tela inteira com a cor 0x000000 (preto). */
void fb_clear(void);

/* Coloca um único pixel. Ignora se estiver fora da tela. */
void fb_putpixel(uint32_t x, uint32_t y, uint32_t color);

/* Lê um pixel como 0x00RRGGBB. Retorna 0 fora da tela. */
uint32_t fb_getpixel(uint32_t x, uint32_t y);

/* Desenha um retângulo preenchido (não recortado além dos limites da tela). */
void fb_drawrect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);

/* O mesmo retângulo, mas por cantos: (x1, y1) até (x2, y2) inclusivos.
 * Cantos invertidos são normalizados e o que passar da tela é recortado. */
void fb_draw_rect(uint32_t x1, uint32_t y1, uint32_t x2, uint32_t y2,
                  uint32_t color);

/* Desenha uma imagem BMP do disco (módulos do GRUB).
 *
 * path   : caminho a partir da raiz dos módulos, ex: "/system/bitmap/face.bmp"
 * x, y   : canto superior-left onde a imagem será colocada. Valores negativos
 *          são permitidos: a parte fora da tela é recortada, o que permite
 *          desenhar uma imagem maior que a tela centralizada (modo cover).
 * scale_x, scale_y : fator de escala. 1.0 = tamanho nativo. 0.5 = metade.
 *                     Valores menores que 1 fazem downsample (nearest neighbour).
 *                     Valores maiores que 1 fazem upsample (repetição de pixels).
 * id     : nome/ID opcional para registrar a imagem e re-escalá-la depois.
 *          Passe NULL se não quiser registrar.
 *
 * BMP não comprimido (BI_RGB) de 24 ou 32 bits e PNG de 8 bits
 * (tipos 0/2/3/4/6, sem interlace) são suportados. O formato é escolhido
 * pela assinatura do arquivo. */
void fb_draw_image(const char* path, int32_t x, int32_t y,
                   float scale_x, float scale_y, const char* id);

/* Reads the pixel size of an image module (BMP or PNG) without drawing it.
 * Returns 1 on success. */
int fb_image_size(const char* path, uint32_t* out_width, uint32_t* out_height);

/* Re-renderiza uma imagem já registrada (por fb_draw_image com id).
 *
 * id      : nome/ID usado no desenho original.
 * scale_x, scale_y : novo fator de escala (mesma semântica de fb_draw_image:
 *                    1.0 = tamanho nativo, 0.5 = metade, 2.0 = dobro, etc.).
 *
 * A área ocupada pela imagem anterior é limpa com preto antes de redesenhar,
 * evitando "fantasmas" na tela. */
void fb_rescale_image(const char* id, float scale_x, float scale_y);

/* Re-renderiza uma imagem já registrada (por fb_draw_image com id) com uma
 * nova opacidade.
 *
 * id    : nome/ID usado no desenho original.
 * alpha : opacidade nova na mesma base das escalas: 1.0 = opaca (o padrão),
 *         0.5 = metade, 0.0 = invisível. Valores fora de 0..1 são cortados.
 *
 * A área ocupada pela imagem anterior é limpa com preto antes de redesenhar
 * (como em fb_rescale_image); o que estiver por baixo dela não é preservado. */
void fb_alpha(const char* id, float alpha);

#endif
