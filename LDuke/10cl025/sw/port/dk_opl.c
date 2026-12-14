/* dk_opl.c -- LDuke: the PC's AdLib ports for Apogee's OPL2 driver (audiolib/al_midi.c, unchanged) */
/* */
/* al_midi.c writes a register with outp(0x388, register) then outp(0x389, data), and reads the port in */
/* between to wait (the AdLib needed time). Here the two writes are the machine's R_OPL writes (as */
/* LDoom's music: the register without OPL_ADDR, then the data with it); reads answer 0 (no timer flags: */
/* the game never asks for the chip's detection, dk_music.c starts the driver directly). _enable / _disable */
/* (dos.h) are the DOS interrupt calls of audiolib/midi.c: the tick runs the music, nothing to switch. */
#include <stdint.h>
/* the port; the DOS names */
#include "lduke.h"
#include "conio.h"
#include "dos.h"

/* the AdLib's ports: the register select (even) and the data (odd) */
#define PORT_DATA_BIT 1u
/* a register number / data byte */
#define BYTE_MASK 0xFFu
/* the OPL2's registers: the first and last, and the value that silences a channel's key */
#define REG_FIRST 0x01u
#define REG_LAST 0xF5u
/* the key-on registers (B0 .. B8) and the channels */
#define REG_KEYON 0xB0u
#define CHANNELS 9u

/* one write to the chip (waits while its FIFO is busy) */
static void opl_write(uint32_t ui32_value)
{
    while ((IO_REG(R_OPL) & OPL_BUSY) != 0u)
    {
    }
    IO_REG(R_OPL) = ui32_value;
}

/* a byte to a port: the register select or the data */
int outp(unsigned ui_port, int i_value)
{
/* local variables */
    uint32_t ui32_value;

/* start values */
    ui32_value = (uint32_t)i_value & BYTE_MASK;
    if ((ui_port & PORT_DATA_BIT) != 0u)
    {
/* the data */
        opl_write(OPL_ADDR | ui32_value);
    }
    else
    {
/* the register */
        opl_write(ui32_value);
    }
    return i_value;
}

/* a byte from a port: the status (no timer flags) */
int inp(unsigned ui_port)
{
    (void)ui_port;
    return 0;
}

/* interrupts on (nothing to do) */
void _enable(void)
{
}

/* interrupts off (nothing to do) */
void _disable(void)
{
}

/* every register to 0: all keys off, all operators silent */
void opl_reset(void)
{
/* local variables */
    uint32_t ui32_reg;

/* start values */
    ui32_reg = 0;
    for (ui32_reg = 0; ui32_reg < CHANNELS; ui32_reg++)
    {
        opl_write(REG_KEYON + ui32_reg);
        opl_write(OPL_ADDR);
    }
/* the rest */
    for (ui32_reg = REG_FIRST; ui32_reg <= REG_LAST; ui32_reg++)
    {
        opl_write(ui32_reg);
        opl_write(OPL_ADDR);
    }
}
