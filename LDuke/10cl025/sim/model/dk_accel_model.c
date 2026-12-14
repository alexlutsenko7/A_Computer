/* dk_accel_model.c -- LDuke: the drawing unit (rtl/dk_accel.v) as a C model (dk_accel_model.h) */
/* */
/* The commands as sw/common/lduke_hw.h describes them. The parameters stay as written: the unit steps its */
/* own copies of the places (VPL0..3), so a parameter the CPU did not write again keeps its value. */
/* Time (an estimate in unit clocks): a command, a pixel, a line fill of the texel or shade table cache */
/* (8 KB each, direct-mapped, 32-byte lines), a line of a copy. */
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include "dk_accel_model.h"

/* the time estimate (rtl/dk_accel.v's states): a command, a pixel drawn (8 states), a texel left out (5), a */
/* line fill (the request through lq_bus, 8 words, the read again), a copied line (read and written) */
#define CMD_CYCLES 2ull
#define PIXEL_CYCLES 8ull
#define SKIP_CYCLES 5ull
#define FILL_CYCLES 24ull
#define COPY_CYCLES 32ull
/* the command's fields */
#define KIND_MASK 0xC0000000u
#define OP_MASK 0x30000000u
#define IDX_MASK 0x1Fu
#define OP_SHIFT 28
/* the copy's line, the masked texel, the columns, a shift's bits, a word's bits, a cache line (log 2) */
#define LINE_BYTES 32u
#define TRANSPARENT 255u
#define COLUMNS 4u
#define SHIFT_MASK 0x1Fu
#define WORD_BITS 32u
#define LINE_SHIFT 5u
/* yes / no */
#define YES 1u
#define NO 0u

/* a byte of the SDRAM as the unit addresses it */
static uint8_t *mem(acc_model_t *ps_unit, uint32_t ui32_addr)
{
    return ps_unit->pui8_mem + (ui32_addr & ACC_ADDR_MASK);
}

/* a read through one of the unit's caches: its time (a line fill on a miss) */
static uint64_t cache_read(acc_model_t *ps_unit, uint32_t *pui32_tags, uint32_t ui32_addr)
{
/* local variables */
    uint64_t ui64_cost;
    uint32_t ui32_line;

/* start values */
    ui64_cost = 0;
    ui32_line = (ui32_addr & ACC_ADDR_MASK) >> LINE_SHIFT;
/* a tag is the line number + 1 (0 = empty) */
    if (pui32_tags[ui32_line % ACC_MODEL_LINES] != (ui32_line + 1u))
    {
        pui32_tags[ui32_line % ACC_MODEL_LINES] = ui32_line + 1u;
        ui64_cost = FILL_CYCLES;
        ps_unit->ui64_fills++;
    }
    return ui64_cost;
}

/* one pixel: the texel (texel 255 left out when masked), its shade, written; its time */
static uint64_t pixel(acc_model_t *ps_unit, uint32_t ui32_tex, uint32_t ui32_pal, uint32_t ui32_dest, uint32_t ui32_masked)
{
/* local variables */
    uint64_t ui64_cost;
    uint32_t ui32_texel;

/* start values */
    ui64_cost = SKIP_CYCLES + cache_read(ps_unit, ps_unit->aui32_ttag, ui32_tex);
    ui32_texel = *mem(ps_unit, ui32_tex);
    if ((ui32_masked == NO) || (ui32_texel != TRANSPARENT))
    {
        ui64_cost += PIXEL_CYCLES - SKIP_CYCLES;
/* the shade table's byte */
        ui64_cost += cache_read(ps_unit, ps_unit->aui32_ptag, ui32_pal + ui32_texel);
        *mem(ps_unit, ui32_dest) = *mem(ps_unit, ui32_pal + ui32_texel);
        if (ps_unit->pf_on_write != NULL)
        {
            ps_unit->pf_on_write(ui32_dest & ACC_ADDR_MASK);
        }
    }
    ps_unit->ui64_px++;
    return ui64_cost;
}

/* one command done; its time */
uint64_t acc_model_exec(acc_model_t *ps_unit, uint32_t ui32_hi, uint32_t ui32_lo)
{
/* local variables */
    uint32_t aui32_vpl[COLUMNS];
    uint32_t *pui32_p;
    uint32_t ui32_byte;
    uint64_t ui64_cost;
    uint32_t ui32_op;
    uint32_t ui32_count;
    uint32_t ui32_row;
    uint32_t ui32_col;
    uint32_t ui32_shift;
    uint32_t ui32_bits;
    uint32_t ui32_i4;
    uint32_t ui32_i5;
    uint32_t ui32_src;
    uint32_t ui32_masked;

/* start values */
    pui32_p = ps_unit->aui32_p;
    ui64_cost = CMD_CYCLES;
    ui32_op = ui32_hi & OP_MASK;
    ui32_count = (ui32_hi >> ACC_COUNT_SHIFT) & ACC_COUNT_MAX;
    ui32_row = 0;
    ui32_col = 0;
    ui32_shift = pui32_p[ACC_P_SHIFT] & SHIFT_MASK;
    ui32_bits = (pui32_p[ACC_P_SHIFT] >> ACC_HBITS_SHIFT) & SHIFT_MASK;
    ui32_i4 = pui32_p[ACC_P_VPL0 + 1u];
    ui32_i5 = pui32_p[ACC_P_VPL0];
    ui32_src = 0;
    ui32_byte = 0;
    ui32_masked = (ui32_op == ACC_OP_MVLINE) ? YES : NO;
    memcpy(aui32_vpl, &pui32_p[ACC_P_VPL0], sizeof(aui32_vpl));
/* the kinds: flush, a parameter, a drawing */
    if ((ui32_hi & KIND_MASK) == ACC_K_FLUSH)
    {
        memset(ps_unit->aui32_ttag, 0, sizeof(ps_unit->aui32_ttag));
        memset(ps_unit->aui32_ptag, 0, sizeof(ps_unit->aui32_ptag));
    }
    else if ((ui32_hi & KIND_MASK) == ACC_K_PARAM)
    {
        if ((ui32_hi & IDX_MASK) < ACC_PARAMS)
        {
            pui32_p[ui32_hi & IDX_MASK] = ui32_lo;
        }
    }
    else if ((ui32_op == ACC_OP_VLINE) || (ui32_op == ACC_OP_MVLINE))
    {
/* four columns, row by row */
        ps_unit->aui64_op_px[ui32_op >> OP_SHIFT] += ui32_count * COLUMNS;
        ps_unit->aui64_op_cmds[ui32_op >> OP_SHIFT]++;
        for (ui32_row = 0; ui32_row < ui32_count; ui32_row++)
        {
            for (ui32_col = 0; ui32_col < COLUMNS; ui32_col++)
            {
                ui64_cost += pixel(ps_unit, pui32_p[ACC_P_TEX0 + ui32_col] + (aui32_vpl[ui32_col] >> ui32_shift),
                                   pui32_p[ACC_P_PAL0 + ui32_col], ui32_lo + (ui32_row * pui32_p[ACC_P_BPL]) + ui32_col, ui32_masked);
                aui32_vpl[ui32_col] += pui32_p[ACC_P_VIN0 + ui32_col];
            }
        }
    }
    else if (ui32_op == ACC_OP_HLINE)
    {
/* a row leftwards */
        ps_unit->aui64_op_px[ui32_op >> OP_SHIFT] += ui32_count;
        ps_unit->aui64_op_cmds[ui32_op >> OP_SHIFT]++;
        for (ui32_row = 0; ui32_row < ui32_count; ui32_row++)
        {
            ui32_src = ((ui32_i5 >> ui32_shift) << ui32_bits) | (ui32_i4 >> ((WORD_BITS - ui32_bits) & SHIFT_MASK));
            ui64_cost += pixel(ps_unit, pui32_p[ACC_P_TEX0] + ui32_src, pui32_p[ACC_P_PAL0], ui32_lo - ui32_row, NO);
            ui32_i5 -= pui32_p[ACC_P_VIN0];
            ui32_i4 -= pui32_p[ACC_P_VIN0 + 1u];
        }
    }
    else
    {
/* the copy: line by line */
        ps_unit->aui64_op_px[ui32_op >> OP_SHIFT] += ui32_count;
        ps_unit->aui64_op_cmds[ui32_op >> OP_SHIFT]++;
        for (ui32_row = 0; ui32_row < ui32_count; ui32_row++)
        {
            memmove(mem(ps_unit, ui32_lo + (ui32_row * LINE_BYTES)), mem(ps_unit, pui32_p[ACC_P_TEX0] + (ui32_row * LINE_BYTES)),
                    LINE_BYTES);
            ui64_cost += COPY_CYCLES;
            for (ui32_byte = 0; (ps_unit->pf_on_write != NULL) && (ui32_byte < LINE_BYTES); ui32_byte++)
            {
                ps_unit->pf_on_write((ui32_lo + (ui32_row * LINE_BYTES) + ui32_byte) & ACC_ADDR_MASK);
            }
        }
    }
    return ui64_cost;
}
