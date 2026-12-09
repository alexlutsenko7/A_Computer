/* test.c -- LDoom: self-test of the machine for the RTL simulation (sim/tb_ldoom.sv) */
/* */
/* Booted from the flash like the real program. Checks words, half words and bytes through the */
/* data cache (more than the cache holds), the uncached view of the same SDRAM, the registers and */
/* the sound FIFO; prints "PASS" or "FAIL <n>" through the debug register (the testbench shows it). */
#include <stdint.h>
#include "ldoom_hw.h"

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
    if ((i32_fail == 0) && (IO_REG(R_ID) != LDOOM_ID))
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
    ac_num[ONE_I] = '\0';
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
/* the failed test's number */
        say("FAIL ");
        say(ac_num);
        say("\n");
    }
/* done */
    return 0;
}
