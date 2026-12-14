/* start.S -- LDuke program entry (PROG_BASE, jumped to by the boot ROM) and the trap entry */
/* */
/* _start: stack, global pointer, bss cleared, trap vector, main. */
/* trap_entry: all 31 registers are saved in a frame on the stack (x1..x31 at 4..124, x0 = 0 */
/* at 0, so the frame is the register file by number); trap_handler(frame, mcause, mepc, */
/* mtval) returns the address to go on at (dk_trap.c); the registers come back from the */
/* frame, so the handler can change them (emulated loads). Below the frame the float registers the C code */
/* may change (ft0..ft11, fa0..fa7) and fcsr are saved (the 140 Hz tick's sound and music code may use them). */
/* the stack's top (lduke_hw.h STACK_TOP) */
#define STACK_TOP 0x01F00000
/* the frame: 32 words; the float frame: 20 registers + fcsr, 16-byte aligned */
#define FRAME 128
#define FFRAME 96
/* mstatus: interrupts on */
#define MSTATUS_MIE 8
/* mie: the timer interrupt */
#define MIE_MTIE 0x80

    .section .text.start
    .globl _start
_start:
    li sp, STACK_TOP
/* the global pointer (the linker's symbol) */
.option push
.option norelax
    la gp, __global_pointer$
.option pop
/* clear the bss */
    la t0, __bss_start
    la t1, _end
1:
    bgeu t0, t1, 2f
    sw zero, 0(t0)
    addi t0, t0, 4
    j 1b
2:
/* the FPU on (mstatus.FS = initial) */
    li t0, 0x2000
    csrs mstatus, t0
/* traps and interrupts come to trap_entry */
    la t0, trap_entry
    csrw mtvec, t0
    call main
/* main does not return; if it does, wait */
3:
    j 3b

    .align 4
    .globl trap_entry
trap_entry:
    addi sp, sp, -FRAME
    sw zero, 0(sp)
    sw x1, 4(sp)
/* the stack pointer as it was before the trap */
    addi x1, sp, FRAME
    sw x1, 8(sp)
    sw x3, 12(sp)
    sw x4, 16(sp)
    sw x5, 20(sp)
    sw x6, 24(sp)
    sw x7, 28(sp)
    sw x8, 32(sp)
    sw x9, 36(sp)
    sw x10, 40(sp)
    sw x11, 44(sp)
    sw x12, 48(sp)
    sw x13, 52(sp)
    sw x14, 56(sp)
    sw x15, 60(sp)
    sw x16, 64(sp)
    sw x17, 68(sp)
    sw x18, 72(sp)
    sw x19, 76(sp)
    sw x20, 80(sp)
    sw x21, 84(sp)
    sw x22, 88(sp)
    sw x23, 92(sp)
    sw x24, 96(sp)
    sw x25, 100(sp)
    sw x26, 104(sp)
    sw x27, 108(sp)
    sw x28, 112(sp)
    sw x29, 116(sp)
    sw x30, 120(sp)
    sw x31, 124(sp)
/* the float registers the C code may change, fcsr */
    addi sp, sp, -FFRAME
    fsw f0, 0(sp)
    fsw f1, 4(sp)
    fsw f2, 8(sp)
    fsw f3, 12(sp)
    fsw f4, 16(sp)
    fsw f5, 20(sp)
    fsw f6, 24(sp)
    fsw f7, 28(sp)
    fsw f10, 32(sp)
    fsw f11, 36(sp)
    fsw f12, 40(sp)
    fsw f13, 44(sp)
    fsw f14, 48(sp)
    fsw f15, 52(sp)
    fsw f16, 56(sp)
    fsw f17, 60(sp)
    fsw f28, 64(sp)
    fsw f29, 68(sp)
    fsw f30, 72(sp)
    fsw f31, 76(sp)
    csrr t0, fcsr
    sw t0, 80(sp)
/* trap_handler(frame, mcause, mepc, mtval) */
    addi a0, sp, FFRAME
    csrr a1, mcause
    csrr a2, mepc
    csrr a3, mtval
    call trap_handler
    csrw mepc, a0
/* the float registers back */
    lw t0, 80(sp)
    csrw fcsr, t0
    flw f0, 0(sp)
    flw f1, 4(sp)
    flw f2, 8(sp)
    flw f3, 12(sp)
    flw f4, 16(sp)
    flw f5, 20(sp)
    flw f6, 24(sp)
    flw f7, 28(sp)
    flw f10, 32(sp)
    flw f11, 36(sp)
    flw f12, 40(sp)
    flw f13, 44(sp)
    flw f14, 48(sp)
    flw f15, 52(sp)
    flw f16, 56(sp)
    flw f17, 60(sp)
    flw f28, 64(sp)
    flw f29, 68(sp)
    flw f30, 72(sp)
    flw f31, 76(sp)
    addi sp, sp, FFRAME
    lw x1, 4(sp)
    lw x3, 12(sp)
    lw x4, 16(sp)
    lw x5, 20(sp)
    lw x6, 24(sp)
    lw x7, 28(sp)
    lw x8, 32(sp)
    lw x9, 36(sp)
    lw x10, 40(sp)
    lw x11, 44(sp)
    lw x12, 48(sp)
    lw x13, 52(sp)
    lw x14, 56(sp)
    lw x15, 60(sp)
    lw x16, 64(sp)
    lw x17, 68(sp)
    lw x18, 72(sp)
    lw x19, 76(sp)
    lw x20, 80(sp)
    lw x21, 84(sp)
    lw x22, 88(sp)
    lw x23, 92(sp)
    lw x24, 96(sp)
    lw x25, 100(sp)
    lw x26, 104(sp)
    lw x27, 108(sp)
    lw x28, 112(sp)
    lw x29, 116(sp)
    lw x30, 120(sp)
    lw x31, 124(sp)
/* x2 (sp) last */
    lw x2, 8(sp)
    mret

/* interrupts on / off; the old state (ints_off's result) for ints_restore */
    .globl ints_off
ints_off:
    csrrci a0, mstatus, MSTATUS_MIE
    andi a0, a0, MSTATUS_MIE
    ret
    .globl ints_restore
ints_restore:
    csrs mstatus, a0
    ret
/* the timer interrupt on (mie.MTIE) and interrupts on */
    .globl ints_start
ints_start:
    li t0, MIE_MTIE
    csrs mie, t0
    csrsi mstatus, MSTATUS_MIE
    ret
