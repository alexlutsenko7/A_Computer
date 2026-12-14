/* check_test.c -- LDuke: a program for the simulator that makes each of ISS_CHECK's three problems once */
/* */
/* Run with ISS_CHECK=1 ISS_DEFER=1 (run_check_test.sh): the drawing unit's commands wait in the queue until */
/* the CPU reads its busy bit, so */
/*   1. a CPU store into a pixel a queued command writes later: "the unit drew over a newer CPU store" */
/*   2. a CPU load of a pixel a queued command writes later: "the unit wrote a byte the CPU had read already" */
/*   3. a cached load of a line the unit wrote after the line came into the data cache: "a stale cached load" */
/* The simulator's statistics must show 1 / 1 / 1 or more of each. The program then waits. */
#include <stdint.h>
#include "lduke_hw.h"

/* the places: the frame (pixel 0 and 1 of a row), the texture, the shade table */
#define FRAME 0x00100000u
#define TEX 0x00200000u
#define PAL 0x00300000u
/* the texel, its shade */
#define TEXEL 1u
#define SHADE 0x55u
#define CPU_PIXEL 0xAAu
/* the bytes per line, the columns */
#define BPL 320u
#define COLUMNS 4u
/* one row */
#define ONE_ROW 1u

/* a parameter, a command */
static void param(uint32_t ui32_idx, uint32_t ui32_value)
{
    IO_REG(R_ACC_P0 + (4u * ui32_idx)) = ui32_value;
}

/* one row of four columns from the texture's texel 0 to the frame */
static void vline_row(void)
{
    IO_REG(R_ACC_LO) = FRAME;
    IO_REG(R_ACC_HI) = ACC_K_DRAW | ACC_OP_VLINE | (ONE_ROW << ACC_COUNT_SHIFT);
}

/* the test */
int main(void)
{
/* local variables */
    volatile uint8_t *pui8_unc;
    volatile uint8_t *pui8_cached;
    uint32_t ui32_col;
    uint32_t ui32_sum;

/* start values */
    pui8_unc = (volatile uint8_t *)(SDRAM_UNCACHED | FRAME);
    pui8_cached = (volatile uint8_t *)FRAME;
    ui32_col = 0;
    ui32_sum = 0;
/* the texture and the shade table (write-through: in the SDRAM before the next register write) */
    *(volatile uint8_t *)TEX = TEXEL;
    *(volatile uint8_t *)(PAL + TEXEL) = SHADE;
    for (ui32_col = 0; ui32_col < COLUMNS; ui32_col++)
    {
/* all four columns the same */
        param(ACC_P_TEX0 + ui32_col, TEX);
        param(ACC_P_VPL0 + ui32_col, 0u);
        param(ACC_P_VIN0 + ui32_col, 0u);
        param(ACC_P_PAL0 + ui32_col, PAL);
    }
    param(ACC_P_SHIFT, 0u);
    param(ACC_P_BPL, BPL);
/* 1 and 2: the command waits in the queue; the CPU stores pixel 0 and reads pixel 1 */
    vline_row();
    pui8_unc[0] = CPU_PIXEL;
    ui32_sum += pui8_unc[1];
    while ((IO_REG(R_ACC_HI) & ACC_BUSY) != 0u)
    {
    }
/* 3: pixel 2's line into the data cache, the unit writes it, the cached load again */
    ui32_sum += pui8_cached[2];
    vline_row();
    while ((IO_REG(R_ACC_HI) & ACC_BUSY) != 0u)
    {
    }
    ui32_sum += pui8_cached[2];
    IO_REG(R_DEBUG) = 'D';
    IO_REG(R_DEBUG) = '\n';
    return (int)ui32_sum;
}
