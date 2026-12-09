/* test.c -- LQuake: self-test of the machine for the RTL simulation (sim/rtl/tb_lquake.sv; from LDoom's) */
/* */
/* Booted from the flash like the real program. Checks words, half words and bytes through the */
/* data cache (more than the cache holds), the uncached view of the same SDRAM, the registers, */
/* the sound FIFO, and the drawing units through their registers (a whole command, the parameter */
/* window, the one-write span): z spans and textured spans, their results read back; prints "PASS" or */
/* "FAIL <n>" through the debug register (the testbench shows it). */
#include <stdint.h>
#include "lquake_hw.h"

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
/* the drawing units: command kinds, units (the high word), the span fields */
#define K_PARAM 0x40000000u
#define K_ACT 0x80000000u
#define U_SPAN 0x00000000u
#define U_Z 0x30000000u
#define SPAN_V_SHIFT 10
#define SPAN_N_SHIFT 20
/* the z span test: its place (one half word in), the start, the step (16.16), the values */
#define Z_AREA 0x00600000u
#define Z_START 0x00100000u
#define Z_STEP 0x00030000u
#define Z_COUNT 21u
#define Z_SHIFT 16
#define HALF_MASK 0xFFFFu
/* the span test: a 64 x 64 texture, the frame (320 wide), floats as bits */
#define TEX_AREA 0x00400000u
#define TEX_W 64u
#define TEX_X_MUL 3u
#define TEX_Y_MUL 5u
#define FRAME_AREA 0x00500000u
#define FRAME_W 320u
#define F_ZERO 0x00000000u
#define F_ONE 0x3F800000u
#define F_EIGHT 0x41000000u
#define HALF_TEXEL 0x8000u
#define TEX_LAST 0x003F0000u
/* the spans drawn: u, v, count */
#define SPANS 3u
#define SPAN_FIELDS 3u
/* the span unit's parameters */
#define SP_S8 3u
#define SP_T8 4u
#define SP_Z8 5u
#define SP_SU 6u
#define SP_TU 7u
#define SP_ZU 8u
#define SP_SADJ 9u
#define SP_TADJ 10u
#define SP_BBS 11u
#define SP_BBT 12u
#define SP_CB 13u
#define SP_CW 14u
#define SP_VB 15u
#define SP_SW 16u
#define SP_SO 17u
#define SP_TO 18u
#define SP_ZO 19u
#define SP_SV 20u
#define SP_TV 21u
#define SP_ZV 22u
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
#define E_ZSPAN 10
#define E_SPAN 11
#define E_BUSY 12
/* decimal; a two-digit number with its end */
#define TEN 10
#define NUM_LEN 3
/* bytes of a half word */
#define HALF_BYTES 2u
/* one (unsigned) */
#define ONE 1u
/* one */
#define ONE_I 1

/* the spans drawn: u, v, count */
static const uint32_t g_aui32_spans[SPANS][SPAN_FIELDS] = { { 5u, 7u, 30u }, { 20u, 40u, 3u }, { 0u, 0u, 1u } };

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

/* a drawing unit's command */
static void acc_cmd(uint32_t ui32_hi, uint32_t ui32_lo)
{
    IO_REG(R_ACC_LO) = ui32_lo;
    IO_REG(R_ACC_HI) = ui32_hi;
}

/* the units idle (with a limit): 0, or E_BUSY */
static int32_t acc_wait(void)
{
/* local variables */
    uint32_t ui32_n;
    int32_t i32_fail;

/* start values */
    ui32_n = 0;
    i32_fail = E_BUSY;
    for (ui32_n = 0; (ui32_n < (WORDS * TEN)) && (i32_fail != 0); ui32_n++)
    {
        if ((IO_REG(R_ACC_HI) & ACC_BUSY) == 0u)
        {
            i32_fail = 0;
        }
    }
    return i32_fail;
}

/* the z span unit: step by a whole command, the start through the window, the span; the values read back */
static int32_t test_zspan(void)
{
/* local variables */
    volatile uint16_t *pui16_z;
    uint32_t ui32_i;
    int32_t i32_fail;

/* start values: one half word in (the first word half written) */
    pui16_z = (volatile uint16_t *)(SDRAM_UNCACHED | Z_AREA);
    ui32_i = 0;
    acc_cmd(K_PARAM | U_Z | 0u, Z_STEP);
    IO_REG(R_ACC_P0 + 4u) = Z_START;
    acc_cmd(K_ACT | U_Z | Z_COUNT, Z_AREA + HALF_BYTES);
    i32_fail = acc_wait();
    for (ui32_i = 0; (ui32_i < Z_COUNT) && (i32_fail == 0); ui32_i++)
    {
/* the value at each pixel */
        if (pui16_z[ui32_i + ONE] != (uint16_t)(((Z_START + (ui32_i * Z_STEP)) >> Z_SHIFT) & HALF_MASK))
        {
            i32_fail = E_ZSPAN;
        }
    }
    return i32_fail;
}

/* the span unit: a 64 x 64 texture mapped affinely (1 / z = 1: texel = (u, v)); the surface through the */
/* window, the spans one write each; the frame read back */
static int32_t test_span(void)
{
/* local variables */
    volatile uint8_t *pui8_tex;
    volatile uint8_t *pui8_frame;
    uint32_t ui32_i;
    uint32_t ui32_k;
    uint32_t ui32_u;
    uint32_t ui32_v;
    int32_t i32_fail;

/* start values */
    pui8_tex = (volatile uint8_t *)(SDRAM_UNCACHED | TEX_AREA);
    pui8_frame = (volatile uint8_t *)(SDRAM_UNCACHED | FRAME_AREA);
    ui32_i = 0;
    ui32_k = 0;
    ui32_u = 0;
    ui32_v = 0;
/* the texture */
    for (ui32_i = 0; ui32_i < (TEX_W * TEX_W); ui32_i++)
    {
        pui8_tex[ui32_i] = (uint8_t)((((ui32_i % TEX_W) * TEX_X_MUL) + ((ui32_i / TEX_W) * TEX_Y_MUL)) & BYTE_MASK);
    }
/* the surface: s / z = u, t / z = v, 1 / z = 1 (the first parameter addresses the unit) */
    acc_cmd(K_PARAM | U_SPAN | SP_SO, F_ZERO);
    IO_REG(R_ACC_P0 + (4u * SP_TO)) = F_ZERO;
    IO_REG(R_ACC_P0 + (4u * SP_ZO)) = F_ONE;
    acc_cmd(K_PARAM | U_SPAN | SP_SV, F_ZERO);
    acc_cmd(K_PARAM | U_SPAN | SP_TV, F_ONE);
    acc_cmd(K_PARAM | U_SPAN | SP_ZV, F_ZERO);
    IO_REG(R_ACC_P0 + (4u * SP_S8)) = F_EIGHT;
    IO_REG(R_ACC_P0 + (4u * SP_T8)) = F_ZERO;
    IO_REG(R_ACC_P0 + (4u * SP_Z8)) = F_ZERO;
    IO_REG(R_ACC_P0 + (4u * SP_SU)) = F_ONE;
    IO_REG(R_ACC_P0 + (4u * SP_TU)) = F_ZERO;
    IO_REG(R_ACC_P0 + (4u * SP_ZU)) = F_ZERO;
    IO_REG(R_ACC_P0 + (4u * SP_SADJ)) = HALF_TEXEL;
    IO_REG(R_ACC_P0 + (4u * SP_TADJ)) = HALF_TEXEL;
    IO_REG(R_ACC_P0 + (4u * SP_BBS)) = TEX_LAST;
    IO_REG(R_ACC_P0 + (4u * SP_BBT)) = TEX_LAST;
    IO_REG(R_ACC_P0 + (4u * SP_CB)) = TEX_AREA;
    IO_REG(R_ACC_P0 + (4u * SP_CW)) = TEX_W;
    IO_REG(R_ACC_P0 + (4u * SP_VB)) = FRAME_AREA;
    IO_REG(R_ACC_P0 + (4u * SP_SW)) = FRAME_W;
/* the spans */
    for (ui32_i = 0; ui32_i < SPANS; ui32_i++)
    {
        IO_REG(R_ACC_SPAN) = (g_aui32_spans[ui32_i][2] << SPAN_N_SHIFT) | (g_aui32_spans[ui32_i][1] << SPAN_V_SHIFT) | g_aui32_spans[ui32_i][0];
    }
    i32_fail = acc_wait();
/* each pixel: the texel (u + k, v) */
    for (ui32_i = 0; (ui32_i < SPANS) && (i32_fail == 0); ui32_i++)
    {
        ui32_u = g_aui32_spans[ui32_i][0];
        ui32_v = g_aui32_spans[ui32_i][1];
        for (ui32_k = 0; ui32_k < g_aui32_spans[ui32_i][2]; ui32_k++)
        {
            if (pui8_frame[(ui32_v * FRAME_W) + ui32_u + ui32_k] != pui8_tex[(ui32_v * TEX_W) + ui32_u + ui32_k])
            {
                i32_fail = E_SPAN;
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
    if ((i32_fail == 0) && (IO_REG(R_ID) != LQUAKE_ID))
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
    IO_REG(R_VBASE) = FRAME1_BASE;
    if ((i32_fail == 0) && ((IO_REG(R_VBASE) & VBASE_PENDING) == 0))
    {
        i32_fail = E_VBASE;
    }
/* the drawing units */
    if (i32_fail == 0)
    {
        i32_fail = test_zspan();
    }
    if (i32_fail == 0)
    {
        i32_fail = test_span();
    }
/* 0 or the failed test */
    return i32_fail;
}

/* the test, then its result */
int main(void)
{
/* local variables */
    int32_t i32_fail;
    char ac_num[NUM_LEN];

/* start values */
    ac_num[NUM_LEN - ONE_I] = '\0';
    say("TEST\n");
    i32_fail = tests();
/* the test's result */
    if (i32_fail == 0)
    {
        say("PASS\n");
    }
    else
    {
/* the number of the failed test (two digits) */
        ac_num[0] = (char)('0' + (i32_fail / TEN));
        ac_num[ONE_I] = (char)('0' + (i32_fail % TEN));
/* the failed test's number */
        say("FAIL ");
        say(ac_num);
        say("\n");
    }
/* done */
    return 0;
}
