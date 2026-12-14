/* model_test.c -- LDuke: the drawing unit's C model (dk_accel_model.c) against the engine's own loops */
/* */
/* The Build engine's vlineasm4, mvlineasm4 and hlineasm4 (copied below from Chocolate Duke3D's */
/* Engine/src/draw.c, only made to compile alone) draw into one 32 MB memory; the model gets the same work as */
/* the commands sw/port/dk_accel.c sends and draws into a second one. After each case the two memories */
/* must be the same byte for byte; also the column places the program keeps (vplce) must match. */
/* Random cases: textures with transparent texels, shade tables, frames anywhere, all shifts. */
/* */
/* model_test [cases] [seed]    (gcc -O2 -o model_test.exe model_test.c dk_accel_model.c) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dk_accel_model.h"

/* the memory, the frame's place and line length */
#define MEM_BYTES 0x02000000u
#define FRAME_BASE 0x01000000u
#define BPL 320
/* the rows of a screen, the columns, the cases by default */
#define ROWS 200
#define COLUMNS 4
#define CASES 20000
/* the kinds of case */
#define KINDS 3u
#define K_VLINE 0u
#define K_MVLINE 1u
#define K_HLINE 2u
/* random values: a texture's area, a shade table's area, the texel 255 rate (1 in n) */
#define TEX_AREA 0x00800000u
#define PAL_AREA 0x00010000u
#define TRANSPARENT_RATE 8u
#define TRANSPARENT 255u
/* the shifts the engine uses: walls 32 - log2(height); floors: a texture of 2^1 .. 2^HBITS_MAX texels each way */
#define SHIFT_MIN 18u
#define SHIFT_SPAN 14u
#define HBITS_MAX 10u
#define BYTE_MASK 0xFFu
#define SHIFT_MASK 0x1Fu
/* yes / no */
#define YES 1u
#define NO 0u

/* ---- the engine's loops (Chocolate Duke3D Engine/src/draw.c, unchanged apart from the globals) ---- */
#define shld(a,b,c) (((b)>>(32-(c))) | ((a)<<(c)))
int32_t pixelsAllowed = 1000000000;
int32_t vplce[4], vince[4];
intptr_t bufplce[4];
uint8_t* palookupoffse[4];
int32_t ylookup[ROWS + 2];
int32_t asm1, asm2;
uint8_t *globalpalwritten;
static int32_t bytesperline;
static uint8_t mach3_al;
static uint8_t machmv;
static uint8_t machxbits_al;
static uint8_t bitsSetup;
static uint8_t * textureSetup;

void hlineasm4(int32_t numPixels, int32_t shade, uint32_t i4, uint32_t i5, uint8_t *dest){

    int32_t shifter = ((256-machxbits_al) & 0x1f);
    uint32_t source;

    uint8_t * texture = textureSetup;
    uint8_t bits = bitsSetup;

    shade = shade & 0xffffff00;
    numPixels++;

    while (numPixels) {

	    source = i5 >> shifter;
	    source = shld(source,i4,bits);
	    source = texture[source];

		if (pixelsAllowed-- > 0)
			*dest = globalpalwritten[shade|source];

	    dest--;

	    i5 -= asm1;
	    i4 -= asm2;

	    numPixels--;

    }
}

void vlineasm4(int32_t columnIndex, intptr_t framebuffer)
{
    {
        int i;
        uint32_t temp;

        uintptr_t index = (framebuffer + ylookup[columnIndex]);
        uint8_t  *dest= (uint8_t *)(-ylookup[columnIndex]);
        do {
            for (i = 0; i < 4; i++)
            {

        	    temp = ((uint32_t)vplce[i]) >> mach3_al;
        	    temp = (((uint8_t *)(bufplce[i]))[temp]);

				if (pixelsAllowed-- > 0)
        			dest[index+i] = palookupoffse [i] [temp];

	            vplce[i] += vince[i];
            }
            dest += bytesperline;
        } while (((uint32_t)dest - bytesperline) < ((uint32_t)dest));
    }
}

void mvlineasm4(int32_t column, intptr_t framebufferOffset)
{
    int i;
    uint32_t temp;
    uintptr_t index = (framebufferOffset + ylookup[column]);
    uint8_t  *dest = (uint8_t *)(-ylookup[column]);

    do {

		if (pixelsAllowed <= 0)
			return;

        for (i = 0; i < 4; i++)
        {

	      temp = ((uint32_t)vplce[i]) >> machmv;
	      temp = (((uint8_t *)(bufplce[i]))[temp]);
	      if (temp != 255)
		  {
			  if (pixelsAllowed-- > 0)
				dest[index+i] = palookupoffse[i][temp];
		  }
	      vplce[i] += vince[i];
        }
        dest += bytesperline;

    } while (((uint32_t)dest - bytesperline) < ((uint32_t)dest));
}
/* ---- end of the engine's loops ---- */

/* the two memories: the engine's, the model's */
static uint8_t *g_pui8_ref = NULL;
static uint8_t *g_pui8_mod = NULL;
/* the model */
static acc_model_t g_s_unit;

/* a random 32-bit value */
static uint32_t rnd32(void)
{
    return ((uint32_t)(rand() & BYTE_MASK) << 24) | ((uint32_t)(rand() & BYTE_MASK) << 16) | ((uint32_t)(rand() & BYTE_MASK) << 8) |
           (uint32_t)(rand() & BYTE_MASK);
}

/* a parameter and a command for the model, as dk_accel.c sends them */
static void param(uint32_t ui32_idx, uint32_t ui32_value)
{
    (void)acc_model_exec(&g_s_unit, ACC_K_PARAM | ui32_idx, ui32_value);
}

/* a wall case: four columns, the engine's call and the model's commands; YES when the engine's column places */
/* after it are dk_accel.c's (start + step x rows) */
static uint32_t case_vline(uint32_t ui32_masked)
{
/* local variables */
    uint32_t aui32_after[COLUMNS];
    uint32_t ui32_ok;
    uint32_t ui32_col;
    uint32_t ui32_shift;
    uint32_t ui32_rows;
    uint32_t ui32_dest;

/* start values */
    ui32_ok = YES;
    ui32_col = 0;
    ui32_shift = SHIFT_MIN + ((uint32_t)rand() % SHIFT_SPAN);
    ui32_rows = 1u + ((uint32_t)rand() % ROWS);
    ui32_dest = FRAME_BASE + ((uint32_t)rand() % (BPL * ((uint32_t)ROWS - ui32_rows + 1u)));
    for (ui32_col = 0; ui32_col < COLUMNS; ui32_col++)
    {
/* the column's texture, place, step, shade table */
        bufplce[ui32_col] = (intptr_t)(g_pui8_ref + ((uint32_t)rand() % TEX_AREA));
        vplce[ui32_col] = (int32_t)rnd32();
        vince[ui32_col] = (int32_t)(rnd32() >> ((uint32_t)rand() % SHIFT_SPAN));
        palookupoffse[ui32_col] = g_pui8_ref + TEX_AREA + ((uint32_t)rand() % PAL_AREA);
        param(ACC_P_TEX0 + ui32_col, (uint32_t)((uint8_t *)bufplce[ui32_col] - g_pui8_ref));
        param(ACC_P_VPL0 + ui32_col, (uint32_t)vplce[ui32_col]);
        param(ACC_P_VIN0 + ui32_col, (uint32_t)vince[ui32_col]);
        param(ACC_P_PAL0 + ui32_col, (uint32_t)(palookupoffse[ui32_col] - g_pui8_ref));
        aui32_after[ui32_col] = (uint32_t)vplce[ui32_col] + ((uint32_t)vince[ui32_col] * ui32_rows);
    }
    param(ACC_P_SHIFT, ui32_shift);
    param(ACC_P_BPL, BPL);
    (void)acc_model_exec(&g_s_unit, ACC_K_DRAW | ((ui32_masked == YES) ? ACC_OP_MVLINE : ACC_OP_VLINE) | (ui32_rows << ACC_COUNT_SHIFT), ui32_dest);
/* the engine */
    mach3_al = (uint8_t)ui32_shift;
    machmv = (uint8_t)ui32_shift;
    if (ui32_masked == YES)
    {
        mvlineasm4((int32_t)ui32_rows, (intptr_t)(g_pui8_ref + ui32_dest));
    }
    else
    {
        vlineasm4((int32_t)ui32_rows, (intptr_t)(g_pui8_ref + ui32_dest));
    }
/* the places the engine left */
    for (ui32_col = 0; ui32_col < COLUMNS; ui32_col++)
    {
        if ((uint32_t)vplce[ui32_col] != aui32_after[ui32_col])
        {
            ui32_ok = NO;
        }
    }
    return ui32_ok;
}

/* a floor case: one row leftwards */
static void case_hline(void)
{
/* local variables */
    uint32_t ui32_xbits;
    uint32_t ui32_bits;
    uint32_t ui32_count;
    uint32_t ui32_dest;
    uint32_t ui32_i4;
    uint32_t ui32_i5;
    uint32_t ui32_shade;
    uint32_t ui32_tex;
    uint32_t ui32_pal;

/* start values */
    ui32_xbits = 1u + ((uint32_t)rand() % HBITS_MAX);
    ui32_bits = 1u + ((uint32_t)rand() % HBITS_MAX);
    ui32_count = (uint32_t)rand() % BPL;
    ui32_dest = FRAME_BASE + ui32_count + ((uint32_t)rand() % (BPL * ROWS - ui32_count));
    ui32_i4 = rnd32();
    ui32_i5 = rnd32();
    ui32_shade = rnd32();
    ui32_tex = (uint32_t)rand() % TEX_AREA;
    ui32_pal = TEX_AREA + ((uint32_t)rand() % PAL_AREA);
    asm1 = (int32_t)(rnd32() >> ((uint32_t)rand() % SHIFT_SPAN));
    asm2 = (int32_t)(rnd32() >> ((uint32_t)rand() % SHIFT_SPAN));
/* the model: dk_accel.c's acc_hline (the count is the engine's numPixels + 1, the shade row added) */
    param(ACC_P_TEX0, ui32_tex);
    param(ACC_P_PAL0, ui32_pal + (ui32_shade & 0x0000FF00u));
    param(ACC_P_VPL0, ui32_i5);
    param(ACC_P_VPL0 + 1u, ui32_i4);
    param(ACC_P_VIN0, (uint32_t)asm1);
    param(ACC_P_VIN0 + 1u, (uint32_t)asm2);
    param(ACC_P_SHIFT, (((256u - ui32_xbits) & SHIFT_MASK)) | (ui32_bits << ACC_HBITS_SHIFT));
    (void)acc_model_exec(&g_s_unit, ACC_K_DRAW | ACC_OP_HLINE | ((ui32_count + 1u) << ACC_COUNT_SHIFT), ui32_dest);
/* the engine: its shade row is an offset added to globalpalwritten (as hline()'s getpalookup << 8) */
    machxbits_al = (uint8_t)ui32_xbits;
    bitsSetup = (uint8_t)ui32_bits;
    textureSetup = g_pui8_ref + ui32_tex;
    globalpalwritten = g_pui8_ref + ui32_pal;
    hlineasm4((int32_t)ui32_count, (int32_t)(ui32_shade & 0x0000FF00u), ui32_i4, ui32_i5, g_pui8_ref + ui32_dest);
}

/* the test */
int main(int argc, char **argv)
{
/* local variables */
    uint32_t ui32_cases;
    uint32_t ui32_case;
    uint32_t ui32_index;
    uint32_t ui32_kind;
    uint32_t ui32_errors;

/* start values */
    ui32_cases = (argc > 1) ? (uint32_t)atoi(argv[1]) : CASES;
    ui32_case = 0;
    ui32_index = 0;
    ui32_kind = 0;
    ui32_errors = 0;
    srand((argc > 2) ? (unsigned)atoi(argv[2]) : 1u);
    g_pui8_ref = (uint8_t *)malloc(MEM_BYTES);
    g_pui8_mod = (uint8_t *)malloc(MEM_BYTES);
    memset(&g_s_unit, 0, sizeof(g_s_unit));
    g_s_unit.pui8_mem = g_pui8_mod;
/* the same random memory in both, some texels transparent */
    for (ui32_index = 0; ui32_index < MEM_BYTES; ui32_index++)
    {
        g_pui8_ref[ui32_index] = (uint8_t)(((uint32_t)rand() % TRANSPARENT_RATE) == 0u ? TRANSPARENT : ((uint32_t)rand() & BYTE_MASK));
    }
    memcpy(g_pui8_mod, g_pui8_ref, MEM_BYTES);
    for (ui32_index = 0; ui32_index < (ROWS + 2u); ui32_index++)
    {
        ylookup[ui32_index] = (int32_t)(ui32_index * BPL);
    }
    bytesperline = BPL;
/* the cases; a short shade table area: hline's shade rows reach past it (the memory is random everywhere) */
    for (ui32_case = 0; (ui32_case < ui32_cases) && (ui32_errors == 0u); ui32_case++)
    {
        ui32_kind = (uint32_t)rand() % KINDS;
        if (ui32_kind == K_HLINE)
        {
            case_hline();
        }
        else if (case_vline((ui32_kind == K_MVLINE) ? YES : NO) == NO)
        {
/* the column places differ */
            ui32_errors++;
            printf("case %u (kind %u): the column places differ\n", (unsigned)ui32_case, (unsigned)ui32_kind);
        }
        if (memcmp(g_pui8_ref + FRAME_BASE, g_pui8_mod + FRAME_BASE, BPL * ROWS) != 0)
        {
            ui32_errors++;
            printf("case %u (kind %u): the frames differ\n", (unsigned)ui32_case, (unsigned)ui32_kind);
        }
    }
/* the whole memory at the end */
    if ((ui32_errors == 0u) && (memcmp(g_pui8_ref, g_pui8_mod, MEM_BYTES) != 0))
    {
        ui32_errors++;
        printf("the memories differ outside the frame\n");
    }
    printf("%u cases, %llu pixels: %s\n", (unsigned)ui32_case, (unsigned long long)g_s_unit.ui64_px, (ui32_errors == 0u) ? "PASS" : "FAIL");
    return (ui32_errors == 0u) ? 0 : 1;
}
