/* dk_accel.h -- LDuke: the drawing unit's calls (sw/port/dk_accel.c), for the engine's changed draw.c */
#ifndef DK_ACCEL_H
#define DK_ACCEL_H

/* the sized types */
#include <stdint.h>

/* acc_vline4's kinds: every texel drawn (walls), texel 255 left out (masked walls) */
#define NO_MASK 0u
#define WITH_MASK 1u

/* the unit draws (1) or the CPU (0: a test build, -DDK_UNITS_START=0) */
extern uint32_t g_ui32_dk_units;

/* four wall columns (vlineasm4 / mvlineasm4): the engine's vplce / vince / bufplce / palookupoffse */
void acc_vline4(uint32_t ui32_mask, uint32_t ui32_shift, int32_t i32_rows, intptr_t i_dest, int32_t i32_bpl);
/* a floor / ceiling row (hlineasm4): count pixels from the destination leftwards */
void acc_hline(int32_t i32_count, const uint8_t *pui8_pal, uint32_t ui32_i4, uint32_t ui32_i5, const uint8_t *pui8_dest,
               int32_t i32_shifter, uint32_t ui32_bits, const uint8_t *pui8_tex, int32_t i32_asm1, int32_t i32_asm2);
/* a copy of whole 32-byte lines (both addresses 32-byte aligned); waits until it is done */
void acc_copy(uint32_t ui32_src, uint32_t ui32_dst, uint32_t ui32_bytes);
/* wait until the unit is idle and its writes are in the SDRAM */
void acc_sync(void);

#endif
