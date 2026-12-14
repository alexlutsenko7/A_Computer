/* dk_accel.c -- LDuke: the Build engine's three busiest drawing loops on the machine's drawing unit */
/* (rtl/dk_accel.v) */
/* */
/* The engine's changed draw.c (sw/patched/draw.c) calls these instead of its loops: */
/* - acc_vline4: four wall columns side by side (vlineasm4) or masked wall columns (mvlineasm4); */
/* - acc_hline: one floor / ceiling row (hlineasm4); */
/* - acc_copy: the finished picture into the frame the video shows (dk_display.c). */
/* A command's parameters go through the register window (a write only when the value changed: the unit */
/* keeps them), the command itself is two writes. The FIFO holds 256 commands; the unit draws while the CPU */
/* goes on. */
/* The order of the pixels: the game draws through SDRAM_UNCACHED, so the CPU's own pixels and the unit's */
/* both go straight to the SDRAM. Inside drawrooms() every pixel is drawn once (walls, floors, ceilings and the */
/* sky do not overlap), so the unit and the CPU draw at the same time and the CPU waits for the unit at */
/* drawrooms()' end. Everything else (sprites, masked walls, the status bar, the menus) paints over what is */
/* there: outside drawrooms() the CPU waits for each command. */
/* The unit's caches: emptied at each drawrooms() start and after a tile is loaded (its memory may have */
/* held other bytes before). A picture drawn into a tile (setviewtotile .. setviewback: Duke's camera screens) */
/* can be in the CPU's data cache from before: setviewback is followed by reading 8 KB of other memory, which */
/* replaces every line of the 8 KB direct-mapped data cache. */
/* The wrappers (__wrap_*) are put in by the linker (sw/build.sh: -Wl,--wrap=...). */
#include <stdint.h>
#include <stddef.h>
/* the engine's tiles */
#include "tiles.h"
/* the machine, the calls */
#include "lduke_hw.h"
#include "dk_accel.h"

/* the start value of g_ui32_dk_units (a build may set 0: the CPU draws everything) */
#ifndef DK_UNITS_START
#define DK_UNITS_START 1u
#endif
/* the registers */
#define ACC_LO IO_REG(R_ACC_LO)
#define ACC_HI IO_REG(R_ACC_HI)
#define ACC_P(n) IO_REG(R_ACC_P0 + (4u * (n)))
/* the four columns */
#define COLUMNS 4u
/* a shift's bits */
#define SHIFT_MASK 0x1Fu
/* a line of the copy, the data cache's size (bytes) */
#define LINE_BYTES 32u
#define DCACHE_BYTES 8192u
/* yes / no */
#define YES 1u
#define NO 0u

/* the engine's column values (draw.h), its tiles */
extern int32_t vplce[COLUMNS];
extern int32_t vince[COLUMNS];
extern intptr_t bufplce[COLUMNS];
extern uint8_t *palookupoffse[COLUMNS];
/* the engine's functions behind the wrappers */
void __real_drawrooms(int32_t i32_x, int32_t i32_y, int32_t i32_z, int16_t i16_ang, int32_t i32_horiz, int16_t i16_sect);
void __real_TILE_MakeAvailable(int16_t i16_pic);
void __real_setviewback(void);

/* the parameters as the unit has them; memory read to empty the data cache */
static uint32_t g_aui32_shadow[ACC_PARAMS];
static volatile uint32_t g_aui32_evict[DCACHE_BYTES / sizeof(uint32_t)] __attribute__((aligned(32)));
/* the unit draws */
uint32_t g_ui32_dk_units = DK_UNITS_START;
/* the shadow's valid entries (none after a start: the unit may hold a value from before a restart) */
static uint32_t g_ui32_shadow_ok = 0;
/* inside drawrooms(): the CPU does not wait for each command */
static uint32_t g_ui32_async = NO;

/* a parameter, written when the unit does not have it */
static void param(uint32_t ui32_idx, uint32_t ui32_value)
{
    if (((g_ui32_shadow_ok >> ui32_idx) & 1u) == 0u)
    {
        ACC_P(ui32_idx) = ui32_value;
        g_aui32_shadow[ui32_idx] = ui32_value;
        g_ui32_shadow_ok |= 1u << ui32_idx;
    }
    else if (g_aui32_shadow[ui32_idx] != ui32_value)
    {
/* changed */
        ACC_P(ui32_idx) = ui32_value;
        g_aui32_shadow[ui32_idx] = ui32_value;
    }
}

/* a command: low word, then the high word pushes it */
static void command(uint32_t ui32_hi, uint32_t ui32_lo)
{
    ACC_LO = ui32_lo;
    ACC_HI = ui32_hi;
}

/* wait until the unit is idle and its writes are in the SDRAM */
void acc_sync(void)
{
    while ((ACC_HI & ACC_BUSY) != 0u)
    {
    }
}

/* after a command: outside drawrooms() the CPU waits for it */
static void after(void)
{
    if (g_ui32_async == NO)
    {
        acc_sync();
    }
}

/* four wall columns: count rows from the destination down */
void acc_vline4(uint32_t ui32_mask, uint32_t ui32_shift, int32_t i32_rows, intptr_t i_dest, int32_t i32_bpl)
{
/* local variables */
    uint32_t ui32_col;
    uint32_t ui32_op;

/* start values */
    ui32_col = 0;
    ui32_op = (ui32_mask == WITH_MASK) ? ACC_OP_MVLINE : ACC_OP_VLINE;
    for (ui32_col = 0; ui32_col < COLUMNS; ui32_col++)
    {
/* the column's texture, place, step, shade table */
        param(ACC_P_TEX0 + ui32_col, (uint32_t)bufplce[ui32_col] & ACC_ADDR_MASK);
        param(ACC_P_VPL0 + ui32_col, (uint32_t)vplce[ui32_col]);
        param(ACC_P_VIN0 + ui32_col, (uint32_t)vince[ui32_col]);
        param(ACC_P_PAL0 + ui32_col, (uint32_t)(uintptr_t)palookupoffse[ui32_col] & ACC_ADDR_MASK);
    }
    param(ACC_P_SHIFT, ui32_shift & SHIFT_MASK);
    param(ACC_P_BPL, (uint32_t)i32_bpl);
/* the drawing */
    command(ACC_K_DRAW | ui32_op | (((uint32_t)i32_rows & ACC_COUNT_MAX) << ACC_COUNT_SHIFT), (uint32_t)i_dest & ACC_ADDR_MASK);
/* the places after the columns, as the software loop leaves them */
    for (ui32_col = 0; ui32_col < COLUMNS; ui32_col++)
    {
        vplce[ui32_col] = (int32_t)((uint32_t)vplce[ui32_col] + ((uint32_t)vince[ui32_col] * (uint32_t)i32_rows));
    }
    after();
}

/* a floor / ceiling row: count pixels from the destination leftwards */
void acc_hline(int32_t i32_count, const uint8_t *pui8_pal, uint32_t ui32_i4, uint32_t ui32_i5, const uint8_t *pui8_dest,
               int32_t i32_shifter, uint32_t ui32_bits, const uint8_t *pui8_tex, int32_t i32_asm1, int32_t i32_asm2)
{
/* the texture, the shade table, the places and steps, the shifts */
    param(ACC_P_TEX0, (uint32_t)(uintptr_t)pui8_tex & ACC_ADDR_MASK);
    param(ACC_P_PAL0, (uint32_t)(uintptr_t)pui8_pal & ACC_ADDR_MASK);
    param(ACC_P_VPL0, ui32_i5);
    param(ACC_P_VPL0 + 1u, ui32_i4);
    param(ACC_P_VIN0, (uint32_t)i32_asm1);
    param(ACC_P_VIN0 + 1u, (uint32_t)i32_asm2);
    param(ACC_P_SHIFT, ((uint32_t)i32_shifter & SHIFT_MASK) | ((ui32_bits & SHIFT_MASK) << ACC_HBITS_SHIFT));
/* the drawing */
    command(ACC_K_DRAW | ACC_OP_HLINE | (((uint32_t)i32_count & ACC_COUNT_MAX) << ACC_COUNT_SHIFT),
            (uint32_t)(uintptr_t)pui8_dest & ACC_ADDR_MASK);
    after();
}

/* a copy of whole 32-byte lines; waits until it is done */
void acc_copy(uint32_t ui32_src, uint32_t ui32_dst, uint32_t ui32_bytes)
{
/* local variables */
    uint32_t ui32_lines;
    uint32_t ui32_n;

/* start values */
    ui32_lines = ui32_bytes / LINE_BYTES;
    ui32_n = 0;
    while (ui32_lines > 0u)
    {
/* at most ACC_COUNT_MAX lines a command */
        ui32_n = (ui32_lines > ACC_COUNT_MAX) ? ACC_COUNT_MAX : ui32_lines;
        param(ACC_P_TEX0, ui32_src & ACC_ADDR_MASK);
        command(ACC_K_DRAW | ACC_OP_COPY | (ui32_n << ACC_COUNT_SHIFT), ui32_dst & ACC_ADDR_MASK);
        ui32_src += ui32_n * LINE_BYTES;
        ui32_dst += ui32_n * LINE_BYTES;
        ui32_lines -= ui32_n;
    }
    acc_sync();
}

/* the engine's drawrooms(): the unit's caches emptied, the CPU waits at the end */
void __wrap_drawrooms(int32_t i32_x, int32_t i32_y, int32_t i32_z, int16_t i16_ang, int32_t i32_horiz, int16_t i16_sect)
{
    command(ACC_K_FLUSH, 0u);
    g_ui32_async = YES;
/* the rooms */
    __real_drawrooms(i32_x, i32_y, i32_z, i16_ang, i32_horiz, i16_sect);
    g_ui32_async = NO;
    acc_sync();
}

/* a tile made available: when it was loaded, the unit's caches are emptied (behind the commands before) */
void __wrap_TILE_MakeAvailable(int16_t i16_pic)
{
    if (tiles[i16_pic].data == NULL)
    {
        __real_TILE_MakeAvailable(i16_pic);
        command(ACC_K_FLUSH, 0u);
    }
}

/* the picture drawn into a tile is done: the unit's pixels in the SDRAM, the CPU's data cache replaced */
void __wrap_setviewback(void)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_sum;

/* start values */
    ui32_index = 0;
    ui32_sum = 0;
    __real_setviewback();
    acc_sync();
/* one word of every line */
    for (ui32_index = 0; ui32_index < (DCACHE_BYTES / sizeof(uint32_t)); ui32_index += LINE_BYTES / sizeof(uint32_t))
    {
        ui32_sum += g_aui32_evict[ui32_index];
    }
    (void)ui32_sum;
}
