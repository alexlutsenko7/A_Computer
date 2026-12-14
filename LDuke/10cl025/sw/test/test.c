/* test.c -- LDuke: self-test of the machine for the RTL simulation (sim/tb_lduke.sv) */
/* */
/* Booted from the flash like the real program. Checks words, half words and bytes through the */
/* data cache (more than the cache holds), the uncached view of the same SDRAM, the registers, */
/* the sound FIFO and the drawing unit (rtl/dk_accel.v) through its registers: a wall (four columns at an */
/* odd place), a masked wall, a floor row, a flush after the texture changed, a copy; the CPU computes */
/* each pixel as the engine's loops do. Prints "PASS" or "FAIL <n>" through the debug register (the */
/* testbench shows it). */
#include <stdint.h>
#include "lduke_hw.h"

/* the test areas: words (64 KB, more than the 4 KB cache), bytes, the uncached checks */
#define WORD_AREA 0x00100000u
#define WORDS 16384u
#define BYTE_AREA 0x00200000u
#define BYTES 4096u
#define UNC_AREA 0x00300000u
#define UNC_WORDS 256u
/* the word pattern */
#define MIX 0x9E3779B1u
/* the byte pattern's factor */
#define BYTE_MUL 7u
/* bytes of a word, bits of a byte */
#define WORD_BYTES 4u
#define BYTE_BITS 8u
#define BYTE_MASK 0xFFu
/* sound samples written */
#define SAMPLES 10u
/* a sample's value */
#define SAMPLE 0x1234u
/* the error numbers */
#define E_WORDS 1
#define E_BYTES 2
#define E_HALVES 3
#define E_UNC_READ 4
#define E_UNC_WRITE 5
#define E_ID 6
#define E_USEC 7
#define E_SFX 8
#define E_VBASE 9
#define E_VLINE 10
#define E_MVLINE 11
#define E_HLINE 12
#define E_FLUSH 13
#define E_COPY 14
#define E_BUSY 15
/* the drawing unit's test: textures (four columns of COL_BYTES), shade tables, the frame (FRAME_LINES lines), */
/* the copy's destination; the frame's line length */
#define TEX_AREA 0x00400000u
#define COL_BYTES 64u
#define PAL_AREA 0x00410000u
#define PAL_BYTES 512u
#define FRAME_AREA 0x00420000u
#define COPY_AREA 0x00430000u
#define FRAME_LINES 16u
#define BPL 320u
/* the columns, the wall's rows, its place (an odd byte), the place step (one texel per row at shift 24) */
#define COLUMNS 4u
#define ROWS 12u
#define WALL_AT 5u
#define MWALL_AT (4u * BPL + 42u)
#define VSHIFT 24u
#define VSTEP 0x01000000u
/* the floor row: pixels, its right end, its texture (16 x 16: x bits, y bits), places and steps */
#define HCOUNT 37u
#define HLINE_AT (10u * BPL + 200u)
#define HXBITS 4u
#define HYBITS 4u
#define HI4 0x12345678u
#define HI5 0x9ABCDEF0u
#define HSTEP1 0x0731A5C3u
#define HSTEP2 0x01C2D3E4u
#define HSHADE 0x100u
/* the copy: lines of 32 bytes */
#define LINE_BYTES 32u
#define COPY_LINES (FRAME_LINES * BPL / LINE_BYTES)
/* the texel left out by the masked wall; a texel every n is it */
#define TRANSPARENT 255u
#define TRANSPARENT_EVERY 5u
/* a shift's bits, a word's bits */
#define SHIFT_MASK 0x1Fu
#define WORD_BITS 32u
/* the busy wait's limit */
#define BUSY_LIMIT 1000000u
/* decimal; a one-digit number with its end */
#define TEN 10
#define NUM_LEN 2
/* bytes of a half word */
#define HALF_BYTES 2u
/* one (unsigned) */
#define ONE 1u
/* one */
#define ONE_I 1

/* a text through the debug register */
static void say(const char *pc_text)
{
    while (*pc_text != '\0')
    {
        IO_REG(R_DEBUG) = (uint8_t)*pc_text;
/* the next character */
        pc_text++;
    }
}

/* a drawing unit command */
static void acc_cmd(uint32_t ui32_hi, uint32_t ui32_lo)
{
    IO_REG(R_ACC_LO) = ui32_lo;
    IO_REG(R_ACC_HI) = ui32_hi;
}

/* a parameter through the window */
static void acc_param(uint32_t ui32_idx, uint32_t ui32_value)
{
    IO_REG(R_ACC_P0 + (WORD_BYTES * ui32_idx)) = ui32_value;
}

/* the unit idle (with a limit): YES, or NO when it stayed busy */
static uint32_t acc_idle(void)
{
/* local variables */
    uint32_t ui32_n;

/* start values */
    ui32_n = 0;
    while (((IO_REG(R_ACC_HI) & ACC_BUSY) != 0u) && (ui32_n < BUSY_LIMIT))
    {
        ui32_n++;
    }
    return (ui32_n < BUSY_LIMIT) ? ONE : 0u;
}

/* four wall columns with the texture's place i << 24 (masked: texel 255 left out); checked against the */
/* engine's loop; 0 or the error */
static int32_t acc_wall(uint32_t ui32_op, uint32_t ui32_at, int32_t i32_error)
{
/* local variables */
    volatile uint8_t *pui8_frame;
    const uint8_t *pui8_tex;
    const uint8_t *pui8_pal;
    uint32_t ui32_row;
    uint32_t ui32_col;
    uint32_t ui32_texel;
    uint32_t ui32_want;
    int32_t i32_fail;

/* start values */
    pui8_frame = (volatile uint8_t *)(SDRAM_UNCACHED | FRAME_AREA);
    pui8_tex = (const uint8_t *)TEX_AREA;
    pui8_pal = (const uint8_t *)PAL_AREA;
    ui32_row = 0;
    ui32_col = 0;
    ui32_texel = 0;
    ui32_want = 0;
    i32_fail = 0;
    for (ui32_col = 0; ui32_col < COLUMNS; ui32_col++)
    {
/* column i: its texture, place, step, shade table (the second half for odd columns) */
        acc_param(ACC_P_TEX0 + ui32_col, TEX_AREA + (ui32_col * COL_BYTES));
        acc_param(ACC_P_VPL0 + ui32_col, ui32_col << VSHIFT);
        acc_param(ACC_P_VIN0 + ui32_col, VSTEP);
        acc_param(ACC_P_PAL0 + ui32_col, PAL_AREA + ((ui32_col & ONE) * (PAL_BYTES / 2u)));
    }
    acc_param(ACC_P_SHIFT, VSHIFT);
    acc_param(ACC_P_BPL, BPL);
    acc_cmd(ACC_K_DRAW | ui32_op | (ROWS << ACC_COUNT_SHIFT), FRAME_AREA + ui32_at);
    if (acc_idle() == 0u)
    {
        i32_fail = E_BUSY;
    }
/* the engine's loop: pixel = PAL[i][TEX[i][VPL[i] >> 24]] */
    for (ui32_row = 0; (ui32_row < ROWS) && (i32_fail == 0); ui32_row++)
    {
        for (ui32_col = 0; ui32_col < COLUMNS; ui32_col++)
        {
            ui32_texel = pui8_tex[(ui32_col * COL_BYTES) + ui32_col + ui32_row];
            ui32_want = pui8_pal[((ui32_col & ONE) * (PAL_BYTES / 2u)) + ui32_texel];
/* a masked texel leaves the frame's 0 */
            if ((ui32_op == ACC_OP_MVLINE) && (ui32_texel == TRANSPARENT))
            {
                ui32_want = 0;
            }
            if (pui8_frame[ui32_at + (ui32_row * BPL) + ui32_col] != ui32_want)
            {
                i32_fail = i32_error;
            }
        }
    }
    return i32_fail;
}

/* a floor row leftwards, checked against the engine's hlineasm4; 0 or E_HLINE */
static int32_t acc_floor(void)
{
/* local variables */
    volatile uint8_t *pui8_frame;
    const uint8_t *pui8_tex;
    const uint8_t *pui8_pal;
    uint32_t ui32_k;
    uint32_t ui32_i4;
    uint32_t ui32_i5;
    uint32_t ui32_src;
    uint32_t ui32_shift;
    int32_t i32_fail;

/* start values */
    pui8_frame = (volatile uint8_t *)(SDRAM_UNCACHED | FRAME_AREA);
    pui8_tex = (const uint8_t *)TEX_AREA;
    pui8_pal = (const uint8_t *)(PAL_AREA + HSHADE);
    ui32_k = 0;
    ui32_i4 = HI4;
    ui32_i5 = HI5;
    ui32_src = 0;
    ui32_shift = (WORD_BITS - HXBITS) & SHIFT_MASK;
    i32_fail = 0;
    acc_param(ACC_P_TEX0, TEX_AREA);
    acc_param(ACC_P_PAL0, PAL_AREA + HSHADE);
    acc_param(ACC_P_VPL0, HI5);
    acc_param(ACC_P_VPL0 + ONE, HI4);
    acc_param(ACC_P_VIN0, HSTEP1);
    acc_param(ACC_P_VIN0 + ONE, HSTEP2);
    acc_param(ACC_P_SHIFT, ui32_shift | (HYBITS << ACC_HBITS_SHIFT));
    acc_cmd(ACC_K_DRAW | ACC_OP_HLINE | (HCOUNT << ACC_COUNT_SHIFT), FRAME_AREA + HLINE_AT);
    if (acc_idle() == 0u)
    {
        i32_fail = E_BUSY;
    }
/* the engine's loop: source = shld(i5 >> shifter, i4, bits), the row leftwards */
    for (ui32_k = 0; (ui32_k < HCOUNT) && (i32_fail == 0); ui32_k++)
    {
        ui32_src = ((ui32_i5 >> ui32_shift) << HYBITS) | (ui32_i4 >> (WORD_BITS - HYBITS));
        if (pui8_frame[HLINE_AT - ui32_k] != pui8_pal[pui8_tex[ui32_src]])
        {
            i32_fail = E_HLINE;
        }
        ui32_i5 -= HSTEP1;
        ui32_i4 -= HSTEP2;
    }
    return i32_fail;
}

/* the drawing unit's tests; 0 or the first that failed */
static int32_t acc_tests(void)
{
/* local variables */
    volatile uint8_t *pui8_tex;
    volatile uint8_t *pui8_pal;
    volatile uint32_t *pui32_frame;
    volatile uint32_t *pui32_copy;
    uint32_t ui32_i;
    int32_t i32_fail;

/* start values */
    pui8_tex = (volatile uint8_t *)TEX_AREA;
    pui8_pal = (volatile uint8_t *)PAL_AREA;
    pui32_frame = (volatile uint32_t *)(SDRAM_UNCACHED | FRAME_AREA);
    pui32_copy = (volatile uint32_t *)(SDRAM_UNCACHED | COPY_AREA);
    ui32_i = 0;
    i32_fail = 0;
/* textures (every fifth texel transparent), shade tables, the frame cleared (write-through: in the SDRAM */
/* before the unit's next command) */
    for (ui32_i = 0; ui32_i < (COLUMNS * COL_BYTES); ui32_i++)
    {
        pui8_tex[ui32_i] = ((ui32_i % TRANSPARENT_EVERY) == 0u) ? (uint8_t)TRANSPARENT : (uint8_t)(ui32_i * BYTE_MUL);
    }
    for (ui32_i = 0; ui32_i < PAL_BYTES; ui32_i++)
    {
        pui8_pal[ui32_i] = (uint8_t)((ui32_i * MIX) >> (WORD_BITS - BYTE_BITS));
    }
    for (ui32_i = 0; ui32_i < (FRAME_LINES * BPL / WORD_BYTES); ui32_i++)
    {
        pui32_frame[ui32_i] = 0u;
        pui32_copy[ui32_i] = ~0u;
    }
    i32_fail = acc_wall(ACC_OP_VLINE, WALL_AT, E_VLINE);
    if (i32_fail == 0)
    {
        i32_fail = acc_wall(ACC_OP_MVLINE, MWALL_AT, E_MVLINE);
    }
    if (i32_fail == 0)
    {
/* the floor row */
        i32_fail = acc_floor();
    }
    if (i32_fail == 0)
    {
/* new texels: without the flush the unit would still have the old ones; the wall again */
        for (ui32_i = 0; ui32_i < (COLUMNS * COL_BYTES); ui32_i++)
        {
            pui8_tex[ui32_i] = (uint8_t)(~ui32_i * BYTE_MUL) | ONE;
        }
        acc_cmd(ACC_K_FLUSH, 0u);
        i32_fail = acc_wall(ACC_OP_VLINE, WALL_AT, E_FLUSH);
    }
    if (i32_fail == 0)
    {
/* the copy: the frame's lines to COPY_AREA */
        acc_param(ACC_P_TEX0, FRAME_AREA);
        acc_cmd(ACC_K_DRAW | ACC_OP_COPY | (COPY_LINES << ACC_COUNT_SHIFT), COPY_AREA);
        if (acc_idle() == 0u)
        {
            i32_fail = E_BUSY;
        }
        for (ui32_i = 0; (ui32_i < (FRAME_LINES * BPL / WORD_BYTES)) && (i32_fail == 0); ui32_i++)
        {
            if (pui32_copy[ui32_i] != pui32_frame[ui32_i])
            {
                i32_fail = E_COPY;
            }
        }
    }
    return i32_fail;
}

/* the tests; 0 or the first one that failed */
static int32_t tests(void)
{
/* local variables */
    volatile uint32_t *pui32_w;
    volatile uint8_t *pui8_b;
    volatile uint16_t *pui16_h;
/* the uncached view */
    volatile uint32_t *pui32_unc;
    uint32_t ui32_i;
    uint32_t ui32_v;
/* the counter */
    uint32_t ui32_t0;
/* the counter, a value, a time, the result */
    int32_t i32_fail;

/* start values */
    pui32_w = (volatile uint32_t *)WORD_AREA;
    pui8_b = (volatile uint8_t *)BYTE_AREA;
    pui16_h = (volatile uint16_t *)BYTE_AREA;
/* the uncached view of UNC_AREA */
    pui32_unc = (volatile uint32_t *)(SDRAM_UNCACHED | UNC_AREA);
    ui32_i = 0;
    ui32_v = 0;
/* no values yet */
    ui32_t0 = 0;
/* nothing failed yet */
    i32_fail = 0;
/* words through the cache */
    for (ui32_i = 0; ui32_i < WORDS; ui32_i++)
    {
        pui32_w[ui32_i] = (ui32_i * MIX) ^ ui32_i;
    }
    for (ui32_i = 0; (ui32_i < WORDS) && (i32_fail == 0); ui32_i++)
    {
/* read back */
        if (pui32_w[ui32_i] != ((ui32_i * MIX) ^ ui32_i))
        {
            i32_fail = E_WORDS;
        }
    }
/* bytes written, read as bytes and as half words */
    for (ui32_i = 0; ui32_i < BYTES; ui32_i++)
    {
        pui8_b[ui32_i] = (uint8_t)(ui32_i * BYTE_MUL);
    }
    for (ui32_i = 0; (ui32_i < BYTES) && (i32_fail == 0); ui32_i++)
    {
/* read back as bytes */
        if (pui8_b[ui32_i] != (uint8_t)(ui32_i * BYTE_MUL))
        {
            i32_fail = E_BYTES;
        }
    }
    for (ui32_i = 0; (ui32_i < (BYTES / HALF_BYTES)) && (i32_fail == 0); ui32_i++)
    {
/* the half word expected */
        ui32_v = (uint32_t)(uint8_t)((ui32_i * HALF_BYTES) * BYTE_MUL) | ((uint32_t)(uint8_t)(((ui32_i * HALF_BYTES) + ONE) * BYTE_MUL) << BYTE_BITS);
/* two bytes in one half word */
        if (pui16_h[ui32_i] != ui32_v)
        {
            i32_fail = E_HALVES;
        }
    }
/* the cached words, read without the cache */
    for (ui32_i = 0; (ui32_i < UNC_WORDS) && (i32_fail == 0); ui32_i++)
    {
        if (((volatile uint32_t *)(SDRAM_UNCACHED | WORD_AREA))[ui32_i] != ((ui32_i * MIX) ^ ui32_i))
        {
            i32_fail = E_UNC_READ;
        }
    }
/* written without the cache, read through it (never cached before) */
    for (ui32_i = 0; ui32_i < UNC_WORDS; ui32_i++)
    {
        pui32_unc[ui32_i] = ~ui32_i;
    }
    for (ui32_i = 0; (ui32_i < UNC_WORDS) && (i32_fail == 0); ui32_i++)
    {
/* read through the cache */
        if (((volatile uint32_t *)UNC_AREA)[ui32_i] != ~ui32_i)
        {
            i32_fail = E_UNC_WRITE;
        }
    }
/* the registers: ID, the microseconds count */
    if ((i32_fail == 0) && (IO_REG(R_ID) != LDUKE_ID))
    {
        i32_fail = E_ID;
    }
    ui32_t0 = IO_REG(R_USEC);
/* time passes while the bytes are added up */
    for (ui32_i = 0; ui32_i < BYTES; ui32_i++)
    {
        ui32_v += pui8_b[ui32_i];
    }
    if ((i32_fail == 0) && (IO_REG(R_USEC) == ui32_t0))
    {
/* the time stood still */
        i32_fail = E_USEC;
    }
/* the sound FIFO takes samples */
    ui32_t0 = IO_REG(R_SFX) & SFX_FREE_MASK;
    for (ui32_i = 0; ui32_i < SAMPLES; ui32_i++)
    {
        IO_REG(R_SFX) = SAMPLE;
    }
/* ten places fewer (one may have been played meanwhile) */
    ui32_v = IO_REG(R_SFX) & SFX_FREE_MASK;
    if ((i32_fail == 0) && ((ui32_t0 - ui32_v) != SAMPLES) && ((ui32_t0 - ui32_v) != (SAMPLES - ONE)))
    {
        i32_fail = E_SFX;
    }
/* a frame address waits for the next frame */
    IO_REG(R_VBASE) = FB1_BASE;
    if ((i32_fail == 0) && ((IO_REG(R_VBASE) & VBASE_PENDING) == 0))
    {
        i32_fail = E_VBASE;
    }
/* the drawing unit */
    if (i32_fail == 0)
    {
        i32_fail = acc_tests();
    }
/* 0 or the failed test */
    return i32_fail;
}

/* the test, then its result */
int main(void)
{
/* local variables */
    int32_t i32_fail;
    char ac_num[NUM_LEN + 1];

/* start values */
    ac_num[ONE_I] = '\0';
    ac_num[NUM_LEN] = '\0';
    say("TEST\n");
    i32_fail = tests();
/* the test's result */
    if (i32_fail == 0)
    {
        say("PASS\n");
    }
    else
    {
/* the number of the failed test */
        ac_num[0] = (char)('0' + (i32_fail % TEN));
        if (i32_fail >= TEN)
        {
/* two digits */
            ac_num[0] = (char)('0' + (i32_fail / TEN));
            ac_num[ONE_I] = (char)('0' + (i32_fail % TEN));
        }
/* the failed test's number */
        say("FAIL ");
        say(ac_num);
        say("\n");
    }
/* done */
    return 0;
}
