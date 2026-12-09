; Cubic System Software - Boot Assembly
; Minimal multiboot header for GRUB

MBALIGN  equ 1 << 0
MEMINFO  equ 1 << 1
VIDEO    equ 1 << 2
FLAGS    equ MBALIGN | MEMINFO | VIDEO
MAGIC    equ 0x1BADB002
CHECKSUM equ -(MAGIC + FLAGS)

section .multiboot
align 4
    dd MAGIC
    dd FLAGS
    dd CHECKSUM

    ; a.out kludge fields (unused, but must be present)
    dd 0, 0, 0, 0, 0

    ; video request: mode_type 0 = linear graphics, 1280x720x32
    dd 0
    dd 1280
    dd 720
    dd 32

section .bss
align 16
stack_bottom:
    resb 16384
stack_top:

section .text
global _start
extern quartz_main

_start:
    cli
    mov esp, stack_top           ; GRUB leaves paging off, so this is the top
    push ebx                     ; multiboot info pointer (2nd argument)
    push eax                     ; multiboot magic (1st argument)
    call quartz_main
    cli
.hang:
    hlt
    jmp .hang
