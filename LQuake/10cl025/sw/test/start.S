/* start.S -- LQuake's RTL self-test (sw/test; LDoom's): stack, bss cleared, main, then wait */
/* the stack's top (lquake_hw.h STACK_TOP) */
#define STACK_TOP 0x00A40000
    .section .text.start
    .globl _start
_start:
    li sp, STACK_TOP
    la t0, __bss_start
    la t1, _end
1:
    bgeu t0, t1, 2f
    sw zero, 0(t0)
    addi t0, t0, 4
    j 1b
2:
    call main
3:
    j 3b
