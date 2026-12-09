/* start.S -- LQuake boot ROM entry (reset vector BOOT_BASE; LDoom's): stack in the SDRAM, boot_main, then */
/* the program at PROG_BASE, or a wait loop when boot_main found none */
/* the stack's top (lquake_hw.h STACK_TOP) */
#define STACK_TOP 0x00A40000
/* the program's start (lquake_hw.h PROG_BASE) */
#define PROG_BASE 0x00000000

    .section .text.start
    .globl _start
_start:
/* interrupts stay off (reset value); the stack */
    li sp, STACK_TOP
    call boot_main
/* 0: no program, wait for ever */
    beqz a0, 1f
    li t0, PROG_BASE
    jr t0
1:
    j 1b
