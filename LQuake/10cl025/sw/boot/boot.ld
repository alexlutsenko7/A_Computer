/* boot.ld -- LQuake boot ROM (LDoom's): code and constants in the 1 KB block RAM at 0x10000000, no data */
MEMORY
{
    rom (rx) : ORIGIN = 0x10000000, LENGTH = 1K
}
SECTIONS
{
    .text :
    {
        KEEP(*(.text.start))
        *(.text .text.*)
        *(.rodata .rodata.* .srodata .srodata.*)
    } > rom
    /DISCARD/ : { *(.data .data.* .sdata .sdata.* .bss .bss.* .sbss .sbss.* .comment .riscv.attributes) }
}
