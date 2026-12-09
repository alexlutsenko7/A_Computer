/* boot.c -- LQuake's boot ROM (LDoom's, with LQuake's tag): copies the Quake II program from the flash into the SDRAM and starts it */
/* */
/* The machine can sit in any of the flash's three positions and cannot tell which one: the */
/* program is in the ROM area that starts with LQuake's tag (A5 5A 99 66). Its image (+ 0x1000) */
/* has a header (lquake_hw.h, IMG_*): magic, length, the sum of its 32-bit words. If the magic */
/* reads bit-reversed, every byte is turned back (the order the tools wrote it in does not */
/* matter). No tag, a wrong magic or a wrong sum: the whole screen turns red and the CPU waits. */
/* */
/* Runs from block RAM with its stack in the SDRAM; no global variables. */

/* the machine's map and registers */
#include <stdint.h>
#include "lquake_hw.h"

/* flash command: read data; bits of an address byte */
#define FLASH_CMD_READ 0x03u
#define BYTE_BITS 8u
/* the address's three bytes */
#define ADDR_HI_SHIFT 16u
#define ADDR_MID_SHIFT 8u
/* a byte's mask, a byte's top bit */
#define BYTE_MASK 0xFFu
#define BYTE_TOP 0x80u
/* bytes of a word */
#define WORD_BYTES 4u
/* the header's fields (byte offsets) */
#define HDR_LEN 4u
#define HDR_SUM 8u
/* the error colour: red */
#define RED 0x00FF0000u
/* palette entries */
#define PAL_ENTRIES 256u
/* yes / no */
#define YES 1u
#define NO 0u

/* the three ROM areas */
#define FLASH_AREAS 3u
/* one (unsigned) */
#define ONE 1u
/* one */
#define ONE_I 1

/* YES: start.S jumps to the program at PROG_BASE; NO: it waits */
uint32_t boot_main(void);

/* one byte through the flash's SPI port (the chip stays selected) */
static uint32_t spi_byte(uint32_t ui32_out)
{
/* local variables */
    uint32_t ui32_in;

/* start values */
    ui32_in = 0;
/* shift it out, wait for the byte in */
    IO_REG(R_FLASH) = FLASH_SEL | FLASH_GO | (ui32_out & FLASH_DATA);
    while ((IO_REG(R_FLASH) & FLASH_BUSY) != 0)
    {
    }
    ui32_in = IO_REG(R_FLASH) & FLASH_DATA;
/* the byte */
    return ui32_in;
}

/* the bits of a byte in the other order */
static uint32_t reverse8(uint32_t ui32_byte)
{
/* local variables */
    uint32_t ui32_out;
    uint32_t ui32_bit;

/* start values */
    ui32_out = 0;
    ui32_bit = 0;
/* bit 0 becomes bit 7 */
    for (ui32_bit = 0; ui32_bit < BYTE_BITS; ui32_bit++)
    {
        ui32_out = (ui32_out << ONE_I) | ((ui32_byte >> ui32_bit) & ONE);
    }
    return ui32_out;
}

/* select the flash and start reading at ui32_addr */
static void flash_start(uint32_t ui32_addr)
{
/* deselect first (ends an earlier read) */
    IO_REG(R_FLASH) = 0;
    spi_byte(FLASH_CMD_READ);
/* the 24-bit address, high byte first */
    spi_byte((ui32_addr >> ADDR_HI_SHIFT) & BYTE_MASK);
    spi_byte((ui32_addr >> ADDR_MID_SHIFT) & BYTE_MASK);
    spi_byte(ui32_addr & BYTE_MASK);
}

/* the next four bytes as a little-endian word; ui32_rev: bytes bit-reversed */
static uint32_t flash_word(uint32_t ui32_rev)
{
/* local variables */
    uint32_t ui32_word;
    uint32_t ui32_index;
    uint32_t ui32_byte;

/* start values */
    ui32_word = 0;
    ui32_index = 0;
    ui32_byte = 0;
/* the lowest byte comes first */
    for (ui32_index = 0; ui32_index < WORD_BYTES; ui32_index++)
    {
        ui32_byte = spi_byte(0);
        if (ui32_rev == YES)
        {
/* bit-reversed images are turned back */
            ui32_byte = reverse8(ui32_byte);
        }
        ui32_word |= ui32_byte << (ui32_index * BYTE_BITS);
    }
    return ui32_word;
}

/* the whole screen in one colour: the error sign */
static void error_screen(void)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = 0;
/* every palette entry red: whatever the frame holds, it shows red */
    for (ui32_index = 0; ui32_index < PAL_ENTRIES; ui32_index++)
    {
        IO_REG(R_PAL) = (ui32_index << PAL_INDEX_SHIFT) | RED;
    }
    IO_REG(R_VBASE) = FB0_BASE;
}

/* find the ROM area, copy the program: YES = it is there and whole */
uint32_t boot_main(void)
{
/* local variables */
    uint32_t ui32_area;
    uint32_t ui32_found;
    uint32_t ui32_index;
/* the image's header and contents */
    uint32_t ui32_rev;
    uint32_t ui32_magic;
    uint32_t ui32_len;
/* the image's sum */
    uint32_t ui32_sum;
    uint32_t ui32_check;
    uint32_t ui32_word;
/* the copy's sum, a word */
    volatile uint32_t *pui32_dst;
/* where the program goes, the result */
    uint32_t ui32_result;

/* start values */
    ui32_area = 0;
    ui32_found = NO;
    ui32_index = 0;
/* nothing read yet */
    ui32_rev = NO;
    ui32_magic = 0;
    ui32_len = 0;
/* the sums */
    ui32_sum = 0;
    ui32_check = 0;
    ui32_word = 0;
/* the program's place */
    pui32_dst = (volatile uint32_t *)PROG_BASE;
    ui32_result = NO;
    IO_REG(R_CTRL) = CTRL_LED;
/* the area with the tag (its bytes read the same in both bit orders) */
    for (ui32_index = 0; (ui32_index < FLASH_AREAS) && (ui32_found == NO); ui32_index++)
    {
        ui32_area = FLASH_AREA_1 + (ui32_index * (FLASH_AREA_2 - FLASH_AREA_1));
        flash_start(ui32_area);
/* the tag at the area's start */
        if (flash_word(NO) == FLASH_TAG)
        {
            ui32_found = YES;
        }
    }
/* the header: the magic tells the bit order */
    if (ui32_found == YES)
    {
        flash_start(ui32_area + FLASH_IMG_OFFSET);
        ui32_magic = flash_word(NO);
/* bit-reversed: the magic turned back */
        if (ui32_magic != IMG_MAGIC)
        {
            ui32_rev = YES;
            ui32_magic = reverse8(ui32_magic & BYTE_MASK) | (reverse8((ui32_magic >> BYTE_BITS) & BYTE_MASK) << BYTE_BITS) |
                         (reverse8((ui32_magic >> ADDR_HI_SHIFT) & BYTE_MASK) << ADDR_HI_SHIFT) |
                         (reverse8(ui32_magic >> (ADDR_HI_SHIFT + BYTE_BITS)) << (ADDR_HI_SHIFT + BYTE_BITS));
        }
/* the program's length and its sum */
        ui32_len = flash_word(ui32_rev);
/* the program's length and sum */
        ui32_sum = flash_word(ui32_rev);
/* the fourth header word is not used */
        flash_word(ui32_rev);
        if ((ui32_magic != IMG_MAGIC) || (ui32_len > PROG_MAX))
        {
            ui32_found = NO;
        }
    }
/* the program, word by word, and its sum */
    if (ui32_found == YES)
    {
        for (ui32_index = 0; ui32_index < ui32_len; ui32_index += WORD_BYTES)
        {
            ui32_word = flash_word(ui32_rev);
/* into the SDRAM */
            *pui32_dst = ui32_word;
            pui32_dst++;
            ui32_check += ui32_word;
        }
/* the flash deselected */
        IO_REG(R_FLASH) = 0;
/* the flash deselected; the sum must match */
        if (ui32_check == ui32_sum)
        {
            ui32_result = YES;
        }
    }
/* no program: red screen */
    if (ui32_result == NO)
    {
        IO_REG(R_FLASH) = 0;
        error_screen();
    }
/* the result */
    return ui32_result;
}
