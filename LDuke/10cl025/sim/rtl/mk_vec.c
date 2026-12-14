/* mk_vec.c -- LDuke: test vectors for the drawing unit's RTL test (tb_dk_accel.sv) from the C model */
/* */
/* Writes vec.txt: B addr byte = a byte into the SDRAM (backdoor, while the unit is idle), C hi lo = a command, */
/* S = wait until the unit is idle, E addr byte = a byte the SDRAM must hold, X = check them. */
/* The memory: textures (TEX_AREA), shade tables (PAL_AREA), the frame (FRAME), the copy's destination (COPY). */
/* Phases of random commands as sw/port/dk_accel.c sends them (all parameters, VLINE, MVLINE, HLINE, COPY of the */
/* frame); between phases part of the textures is written anew and the next phase starts with a flush, so */
/* cache lines kept over a flush would show. After each phase the frame and the copy are checked. */
/* */
/* mk_vec [phases] [commands per phase] [seed]    (gcc -O2 -o mk_vec.exe mk_vec.c ../model/dk_accel_model.c) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../model/dk_accel_model.h"

/* the memory used: its size, the areas */
#define MEM_BYTES 0x00080000u
#define TEX_AREA 0x00000000u
#define TEX_BYTES 0x00020000u
#define TEX_BASES 0x00010000u
#define PAL_AREA 0x00020000u
#define PAL_BASES 0x0000FF00u
#define FRAME 0x00040000u
#define COPY 0x00060000u
#define FRAME_BYTES 64000u
/* the frame's lines; the copy's lines */
#define BPL 320u
#define ROWS 200u
#define LINE_BYTES 32u
/* defaults: phases, commands per phase; the part of the textures written anew between phases */
#define PHASES 8u
#define COMMANDS 60u
#define RENEW_BYTES 0x2000u
/* the kinds of command, the copy's rate (1 in n) */
#define KINDS 3u
#define COPY_RATE 10u
/* the shifts: walls 18..31; floors: textures of 2^1 .. 2^7 each way */
#define SHIFT_MIN 18u
#define SHIFT_SPAN 14u
#define HBITS_MAX 7u
/* random bytes: 1 in n transparent */
#define TRANSPARENT_RATE 8u
#define TRANSPARENT 255u
#define BYTE_MASK 0xFFu
#define SHIFT_MASK 0x1Fu
/* the columns */
#define COLUMNS 4u

/* the model, its memory; the output */
static acc_model_t g_s_unit;
static uint8_t *g_pui8_mem = NULL;
static FILE *g_ps_out = NULL;

/* a random 32-bit value */
static uint32_t rnd32(void)
{
    return ((uint32_t)(rand() & BYTE_MASK) << 24) | ((uint32_t)(rand() & BYTE_MASK) << 16) | ((uint32_t)(rand() & BYTE_MASK) << 8) |
           (uint32_t)(rand() & BYTE_MASK);
}

/* a random value below n (n may be above RAND_MAX) */
static uint32_t below(uint32_t ui32_n)
{
    return rnd32() % ui32_n;
}

/* a random byte, sometimes transparent */
static uint8_t rnd_byte(void)
{
    return (uint8_t)((below(TRANSPARENT_RATE) == 0u) ? TRANSPARENT : (rnd32() & BYTE_MASK));
}

/* a command: to the model and into the file */
static void command(uint32_t ui32_hi, uint32_t ui32_lo)
{
    (void)acc_model_exec(&g_s_unit, ui32_hi, ui32_lo);
    fprintf(g_ps_out, "C %08X %08X\n", (unsigned)ui32_hi, (unsigned)ui32_lo);
}

/* a parameter */
static void param(uint32_t ui32_idx, uint32_t ui32_value)
{
    command(ACC_K_PARAM | ui32_idx, ui32_value);
}

/* bytes written into the memory (the model's and the SDRAM's) */
static void poke(uint32_t ui32_addr, uint32_t ui32_len)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = 0;
    for (ui32_index = 0; ui32_index < ui32_len; ui32_index++)
    {
        g_pui8_mem[ui32_addr + ui32_index] = rnd_byte();
        fprintf(g_ps_out, "B %05X %02X\n", (unsigned)(ui32_addr + ui32_index), (unsigned)g_pui8_mem[ui32_addr + ui32_index]);
    }
}

/* four wall columns (or masked ones) */
static void cmd_vline(uint32_t ui32_masked)
{
/* local variables */
    uint32_t ui32_col;
    uint32_t ui32_rows;

/* start values */
    ui32_col = 0;
    ui32_rows = 1u + below(ROWS);
    for (ui32_col = 0; ui32_col < COLUMNS; ui32_col++)
    {
        param(ACC_P_TEX0 + ui32_col, TEX_AREA + below(TEX_BASES));
        param(ACC_P_VPL0 + ui32_col, rnd32());
        param(ACC_P_VIN0 + ui32_col, rnd32() >> below(SHIFT_SPAN));
        param(ACC_P_PAL0 + ui32_col, PAL_AREA + below(PAL_BASES));
    }
    param(ACC_P_SHIFT, SHIFT_MIN + below(SHIFT_SPAN));
    param(ACC_P_BPL, BPL);
    command(ACC_K_DRAW | ((ui32_masked != 0u) ? ACC_OP_MVLINE : ACC_OP_VLINE) | (ui32_rows << ACC_COUNT_SHIFT),
            FRAME + below(BPL * (ROWS - ui32_rows + 1u) - COLUMNS));
}

/* a floor row leftwards */
static void cmd_hline(void)
{
/* local variables */
    uint32_t ui32_xbits;
    uint32_t ui32_bits;
    uint32_t ui32_count;

/* start values */
    ui32_xbits = 1u + below(HBITS_MAX);
    ui32_bits = 1u + below(HBITS_MAX);
    ui32_count = 1u + below(BPL);
    param(ACC_P_TEX0, TEX_AREA + below(TEX_BASES));
    param(ACC_P_PAL0, PAL_AREA + below(PAL_BASES));
    param(ACC_P_VPL0, rnd32());
    param(ACC_P_VPL0 + 1u, rnd32());
    param(ACC_P_VIN0, rnd32() >> below(SHIFT_SPAN));
    param(ACC_P_VIN0 + 1u, rnd32() >> below(SHIFT_SPAN));
    param(ACC_P_SHIFT, ((0u - ui32_xbits) & SHIFT_MASK) | (ui32_bits << ACC_HBITS_SHIFT));
    command(ACC_K_DRAW | ACC_OP_HLINE | (ui32_count << ACC_COUNT_SHIFT), FRAME + ui32_count - 1u + below(FRAME_BYTES - ui32_count + 1u));
}

/* the frame copied (some lines of it) to COPY */
static void cmd_copy(void)
{
/* local variables */
    uint32_t ui32_first;
    uint32_t ui32_lines;

/* start values */
    ui32_first = below(FRAME_BYTES / LINE_BYTES);
    ui32_lines = 1u + below((FRAME_BYTES / LINE_BYTES) - ui32_first);
    param(ACC_P_TEX0, FRAME + (ui32_first * LINE_BYTES));
    command(ACC_K_DRAW | ACC_OP_COPY | (ui32_lines << ACC_COUNT_SHIFT), COPY + (ui32_first * LINE_BYTES));
}

/* the expected bytes of an area */
static void expect(uint32_t ui32_addr, uint32_t ui32_len)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = 0;
    for (ui32_index = 0; ui32_index < ui32_len; ui32_index++)
    {
        fprintf(g_ps_out, "E %05X %02X\n", (unsigned)(ui32_addr + ui32_index), (unsigned)g_pui8_mem[ui32_addr + ui32_index]);
    }
}

/* the vectors */
int main(int argc, char **argv)
{
/* local variables */
    uint32_t ui32_phases;
    uint32_t ui32_cmds;
    uint32_t ui32_phase;
    uint32_t ui32_cmd;
    uint32_t ui32_kind;

/* start values */
    ui32_phases = (argc > 1) ? (uint32_t)atoi(argv[1]) : PHASES;
    ui32_cmds = (argc > 2) ? (uint32_t)atoi(argv[2]) : COMMANDS;
    ui32_phase = 0;
    ui32_cmd = 0;
    ui32_kind = 0;
    srand((argc > 3) ? (unsigned)atoi(argv[3]) : 1u);
/* the model's memory: 32 MB as the unit addresses it (only MEM_BYTES used) */
    g_pui8_mem = (uint8_t *)calloc(ACC_ADDR_MASK + 1u, 1);
    memset(&g_s_unit, 0, sizeof(g_s_unit));
    g_s_unit.pui8_mem = g_pui8_mem;
    g_ps_out = fopen("vec.txt", "w");
/* the memory's start: textures, shade tables, the frame, the copy */
    poke(TEX_AREA, TEX_BYTES);
    poke(PAL_AREA, PAL_BASES + 256u);
    poke(FRAME, FRAME_BYTES);
    poke(COPY, FRAME_BYTES);
    for (ui32_phase = 0; ui32_phase < ui32_phases; ui32_phase++)
    {
/* a part of the textures anew (the unit is idle), then a flush */
        if (ui32_phase > 0u)
        {
            poke(TEX_AREA + (below(TEX_BYTES / RENEW_BYTES) * RENEW_BYTES), RENEW_BYTES);
            command(ACC_K_FLUSH, 0u);
        }
        for (ui32_cmd = 0; ui32_cmd < ui32_cmds; ui32_cmd++)
        {
            ui32_kind = below(KINDS);
            if (below(COPY_RATE) == 0u)
            {
                cmd_copy();
            }
            else if (ui32_kind == 2u)
            {
/* a floor row */
                cmd_hline();
            }
            else
            {
                cmd_vline(ui32_kind);
            }
        }
/* the phase's end: wait, check the frame and the copy */
        fprintf(g_ps_out, "S\n");
        expect(FRAME, FRAME_BYTES);
        expect(COPY, FRAME_BYTES);
        fprintf(g_ps_out, "X\n");
    }
    fclose(g_ps_out);
    printf("vec.txt: %u phases, %llu pixels, %llu commands\n", (unsigned)ui32_phases, (unsigned long long)g_s_unit.ui64_px,
           (unsigned long long)(g_s_unit.aui64_op_cmds[0] + g_s_unit.aui64_op_cmds[1] + g_s_unit.aui64_op_cmds[2] + g_s_unit.aui64_op_cmds[3]));
    return 0;
}
