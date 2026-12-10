/* link.ld -- LDoom program: everything from PROG_BASE (0) in the SDRAM, at most 1 MB; the heap */
/* runs from _end up to HEAP_END (syscalls.c), the stack is below STACK_TOP (start.S) */
OUTPUT_ARCH(riscv)
ENTRY(_start)
MEMORY
{
    ram (rwx) : ORIGIN = 0x00000000, LENGTH = 10M
}
SECTIONS
{
    .text :
    {
        KEEP(*(.text.start))
/* the hot functions where they collide least in the instruction cache (build/q2_hot.ld: build.sh, mk_hot.py) */
        INCLUDE build/q2_hot.ld
        *(.text .text.*)
    } > ram
    .rodata : { *(.rodata .rodata.*) . = ALIGN(4); } > ram
    .data :
    {
        *(.data .data.*)
        __global_pointer$ = . + 0x800;
        *(.sdata .sdata.* .srodata .srodata.*)
        . = ALIGN(4);
    } > ram
    .bss (NOLOAD) :
    {
        . = ALIGN(4);
        __bss_start = .;
        *(.sbss .sbss.* .bss .bss.* COMMON)
        . = ALIGN(16);
        _end = .;
    } > ram
    /DISCARD/ : { *(.comment .riscv.attributes) }
}
