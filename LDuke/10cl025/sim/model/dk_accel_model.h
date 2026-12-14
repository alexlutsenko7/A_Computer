/* dk_accel_model.h -- LDuke: the drawing unit (rtl/dk_accel.v) as a C model: what each command does to the */
/* SDRAM, and an estimate of its time. Used by the simulator (sim/iss), the model test (sim/model) and the */
/* RTL test's vectors (sim/rtl). */
#ifndef DK_ACCEL_MODEL_H
#define DK_ACCEL_MODEL_H

/* the sized types, the machine's map */
#include <stdint.h>
#include "../../sw/common/lduke_hw.h"

/* the unit's caches' lines (8 KB each, 32-byte lines) */
#define ACC_MODEL_LINES 256u

/* the unit: the SDRAM (32 MB), its parameters, its two caches' tags (texels, shade tables), counters */
typedef struct
{
    uint8_t *pui8_mem;
    uint32_t aui32_p[ACC_PARAMS];
    uint32_t aui32_ttag[ACC_MODEL_LINES];
    uint32_t aui32_ptag[ACC_MODEL_LINES];
    uint64_t ui64_px;
    uint64_t ui64_fills;
/* pixels and commands per drawing operation (VLINE, MVLINE, HLINE, COPY lines) */
    uint64_t aui64_op_px[4];
    uint64_t aui64_op_cmds[4];
/* called with each byte address the unit writes (NULL: none; the simulator's order check) */
    void (*pf_on_write)(uint32_t ui32_addr);
} acc_model_t;

/* one command (high word, low word) done; its estimated time in unit clocks */
uint64_t acc_model_exec(acc_model_t *ps_unit, uint32_t ui32_hi, uint32_t ui32_lo);

#endif
