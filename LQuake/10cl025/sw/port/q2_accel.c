/* q2_accel.c -- LQuake: Quake II's four drawing loops on the machine's drawing units (rtl/lq_accel.v) */
/* */
/* Commands are 64 bits: ACC_LO (low word) then ACC_HI (high word: kind 31:30, unit 29:28, the rest) pushes */
/* one; a parameter of the unit last addressed is one write through the window (ACC_P(n), n < WINDOW); a */
/* span of the span unit is one write (ACC_SPAN). ACC_HI read: bit 31 busy (commands queued, units drawing, */
/* writes not yet in the SDRAM). The FIFO is 64 commands deep: a full one stops the CPU's write. */
/* - spans (D_DrawSpans16): per surface its gradients, steps, clamps and places; per span one write (the */
/*   unit computes the span's start values) */
/* - surface blocks (R_DrawSurfaceBlock8_mip0..3): eleven parameters and go; the lightmap is a copy in a */
/*   ring of RING buffers; the colormap is a 32-byte aligned copy, loaded into the unit at a new level */
/* - z spans (D_DrawZSpans): the step per surface (the z buffer's place and width when they change); per */
/*   span one command: its start (as the software computes it), count, v and u (the unit finds the address) */
/* - model spans (R_PolysetDrawSpans8_Opaque): thirteen parameters and go; the span packages are in a ring of */
/*   RING arrays (r_polyse.c takes the next one per triangle); the infrared goggles' table is drawn here. */
/* The rings: the units may still read the buffers of queued commands. The FIFO holds 256 commands, a block */
/* command takes at least 12 of them, a model triangle part at least 14: at most 21 buffers wait in the FIFO, */
/* one is being drawn, one is being filled by the CPU; RING (32) is more. */
/* acc_sync waits for the units: the CPU draws itself after it (particles, sprites, alpha surfaces, the 2D */
/* screen), so the model unit's z cache is emptied before its next command. */
#include <stdint.h>
#include <string.h>
#include "ref_soft/r_local.h"
#include "lquake.h"

/* the registers */
#define ACC_LO IO_REG(R_ACC_LO)
#define ACC_HI IO_REG(R_ACC_HI)
#define ACC_SPAN IO_REG(R_ACC_SPAN)
#define ACC_P(n) IO_REG(R_ACC_P0 + (4u * (n)))
/* the window's parameters; the unit's place in the high word */
#define WINDOW 20u
#define UNIT_SHIFT 28
#define UNIT_MASK (3u << UNIT_SHIFT)
/* command kinds, units (high word) */
#define K_FLUSH 0x00000000u
#define K_PARAM 0x40000000u
#define K_ACT 0x80000000u
#define K_GO 0xC0000000u
#define U_SPAN 0x00000000u
#define U_BLK 0x10000000u
#define U_POLY 0x20000000u
#define U_Z 0x30000000u
/* no unit addressed yet */
#define U_NONE 0xFFFFFFFFu
/* a span's fields */
#define SPAN_V_SHIFT 10
#define SPAN_N_SHIFT 20
/* the z spans' fixed point (as D_DrawZSpans) */
#define ZSTEP_SCALE ((float)0x8000 * (float)0x10000)
/* the steps over 8 pixels */
#define SEG_PIXELS 8.0f
/* the rings (see above), the colormap's size, a lightmap's words, the SDRAM address bits */
#define RING 32
#define CMAP_BYTES 16384
#define LIGHT_WORDS 1024
#define ADDR_MASK 0x01FFFFFFu
#define LINE_ALIGN 32
/* the console variable lq_units (a test: the units that draw; the others' work done by the CPU): its bits, */
/* all on at the start */
#define UB_SPAN 1u
#define UB_BLK 2u
#define UB_POLY 4u
#define UB_Z 8u
/* (a build may set another start value: -DLQ_UNITS_START=n) */
#ifndef LQ_UNITS_START
#define UNITS_ALL "15"
#else
#define UNITS_TEXT(n) #n
#define UNITS_STR(n) UNITS_TEXT(n)
#define UNITS_ALL UNITS_STR(LQ_UNITS_START)
#endif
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
/* the block unit's */
#define BK_SRC 0u
#define BK_DEST 1u
#define BK_LIGHT 2u
#define BK_LW 3u
#define BK_NV 4u
#define BK_STS 5u
#define BK_SRB 6u
#define BK_SMAX 7u
#define BK_SBACK 8u
#define BK_CMAP 9u
#define BK_MIP 10u
/* the mips */
#define MIP0 0u
#define MIP1 1u
#define MIP2 2u
#define MIP3 3u
/* the z span unit's; a span by place: count, v, u in the high word */
#define ZS_STEP 0u
#define ZS_IZI 1u
#define ZS_ZBASE 2u
#define ZS_ZW 3u
#define ZS_N_SHIFT 17
#define ZS_V_SHIFT 9
/* a span package array: a triangle is clipped to the 240-line view, so at most 240 packages and the end mark */
#define PK_LINES 256
/* the model unit's */
#define PO_PK 0u
#define PO_ASP 1u
#define PO_ERR 2u
#define PO_UP 3u
#define PO_DOWN 4u
#define PO_EXTRA 5u
#define PO_BASE 6u
#define PO_ZS 7u
#define PO_LS 8u
#define PO_STW 9u
#define PO_SF 10u
#define PO_TF 11u
#define PO_SKW 12u
/* yes / no */
#define YES 1
#define NO 0

/* a span package as r_polyse.c makes it (32 bytes) */
typedef struct
{
    void *p_dest;
    short *pi16_z;
    int i_count;
    byte *pui8_tex;
    int i_sfrac;
    int i_tfrac;
    int i_light;
    int i_zi;
} lq_spanpackage_t;

/* the colormap's copy, the lightmaps' ring, the span packages' ring */
static unsigned char g_aui8_cmap[CMAP_BYTES] __attribute__((aligned(LINE_ALIGN)));
static unsigned g_aaui_lights[RING][LIGHT_WORDS] __attribute__((aligned(LINE_ALIGN)));
static lq_spanpackage_t g_aas_spans[RING][PK_LINES] __attribute__((aligned(LINE_ALIGN)));

/* the lightmap the block unit reads (r_surf.c) */
unsigned *lq_lights = g_aaui_lights[0];
/* the rings' last slots; the CPU may have drawn into the z buffer; the level the colormap was loaded for */
static int32_t g_i32_light = 0;
static int32_t g_i32_span = 0;
static int32_t g_i32_ztouched = YES;
static int g_i_regseq = -1;
/* the unit the last ACC_HI write addressed (the window's parameters go to it) */
static uint32_t g_ui32_unit = U_NONE;
/* the console variable lq_units */
static cvar_t *g_ps_units = NULL;
/* how often the units went idle (r_surf.c: cache entries drawn again in place before that are done) */
unsigned lq_sync_count = 0u;
/* the z buffer's place and width the z unit has (U_NONE: not sent yet) */
static uint32_t g_ui32_zbase = U_NONE;
static uint32_t g_ui32_zw = U_NONE;

/* Quake II's (r_surf.c, r_polyse.c, r_light.c, r_image.c) */
extern unsigned char *pbasesource;
extern void *prowdestbase;
extern unsigned *r_lightptr;
extern int r_lightwidth;
extern int r_numvblocks;
extern int sourcetstep;
extern int surfrowbytes;
extern int r_stepback;
extern unsigned char *r_sourcemax;
extern int d_aspancount;
extern int errorterm;
extern int erroradjustup;
extern int erroradjustdown;
extern int d_countextrastep;
extern int ubasestep;
extern int r_zistepx;
extern int r_lstepx;
extern int a_ststepxwhole;
extern int a_sstepxfrac;
extern int a_tstepxfrac;
extern unsigned blocklights[LIGHT_WORDS];
extern int registration_sequence;
/* the software's model span drawer (r_polyse.c), for the infrared goggles */
void R_PolysetDrawSpans8_Opaque_sw(lq_spanpackage_t *ps_pk);
/* the software's other drawers (r_scan.c, r_surf.c), for lq_units */
void D_DrawSpans16_sw(espan_t *ps_span);
void D_DrawZSpans_sw(espan_t *ps_span);
void R_DrawSurfaceBlock8_mip0_sw(void);
void R_DrawSurfaceBlock8_mip1_sw(void);
void R_DrawSurfaceBlock8_mip2_sw(void);
void R_DrawSurfaceBlock8_mip3_sw(void);

/* a float's bits */
static uint32_t fbits(float f_value)
{
/* local variables */
    uint32_t ui32_bits;

/* start values */
    ui32_bits = 0;
    memcpy(&ui32_bits, &f_value, sizeof(ui32_bits));
    return ui32_bits;
}

/* a whole command */
static void cmd(uint32_t ui32_hi, uint32_t ui32_lo)
{
    ACC_LO = ui32_lo;
    ACC_HI = ui32_hi;
    g_ui32_unit = ui32_hi & UNIT_MASK;
}

/* a parameter: one write through the window when the unit is the addressed one, else a whole command */
static void param(uint32_t ui32_unit, uint32_t ui32_idx, uint32_t ui32_value)
{
    if ((ui32_unit == g_ui32_unit) && (ui32_idx < WINDOW))
    {
        ACC_P(ui32_idx) = ui32_value;
    }
    else
    {
        cmd(K_PARAM | ui32_unit | ui32_idx, ui32_value);
    }
}

/* wait until the units are idle; the CPU may draw into the z buffer after this */
void acc_sync(void)
{
    while ((ACC_HI & ACC_BUSY) != 0u)
    {
    }
    g_i32_ztouched = YES;
/* r_surf.c: commands queued before this are done */
    lq_sync_count++;
}

static void spans_unit(espan_t *ps_span);

/* a unit draws (lq_units' bit set); when not, the units are waited for: the CPU draws instead */
static uint32_t unit_on(uint32_t ui32_bit)
{
/* local variables */
    uint32_t ui32_on;

/* start values */
    ui32_on = YES;
    if (g_ps_units == NULL)
    {
/* the variable made once (not saved with the settings) */
        g_ps_units = ri.Cvar_Get("lq_units", UNITS_ALL, 0);
    }
    if ((((uint32_t)g_ps_units->value) & ui32_bit) == 0u)
    {
        ui32_on = NO;
        acc_sync();
    }
    return ui32_on;
}

/* each frame: at a new level (textures, colormap) the block unit's texel cache emptied and the colormap */
/* loaded into it */
void acc_frame(void)
{
    if (registration_sequence != g_i_regseq)
    {
        g_i_regseq = registration_sequence;
        acc_sync();
        memcpy(g_aui8_cmap, vid.colormap, CMAP_BYTES);
        param(U_BLK, BK_CMAP, (uint32_t)g_aui8_cmap & ADDR_MASK);
        cmd(K_FLUSH | U_BLK, 0u);
    }
}

/* a surface's lightmap into the next ring slot */
void acc_lightmap(int i_smax, int i_tmax)
{
    g_i32_light = (g_i32_light + 1) % RING;
    lq_lights = g_aaui_lights[g_i32_light];
    memcpy(lq_lights, blocklights, (size_t)(i_smax * i_tmax) * sizeof(unsigned));
}

/* the next package array for a triangle */
void *acc_spans(void)
{
    g_i32_span = (g_i32_span + 1) % RING;
    return g_aas_spans[g_i32_span];
}

/* a surface's spans */
void D_DrawSpans16(espan_t *ps_span)
{
    if (unit_on(UB_SPAN) == NO)
    {
/* the CPU draws them */
        D_DrawSpans16_sw(ps_span);
    }
    else
    {
        spans_unit(ps_span);
    }
}

/* a surface's spans on the span unit */
static void spans_unit(espan_t *ps_span)
{
/* the surface: its gradients (the unit computes each span's start from them) */
    param(U_SPAN, SP_SO, fbits(d_sdivzorigin));
    param(U_SPAN, SP_TO, fbits(d_tdivzorigin));
    param(U_SPAN, SP_ZO, fbits(d_ziorigin));
    param(U_SPAN, SP_SV, fbits(d_sdivzstepv));
    param(U_SPAN, SP_TV, fbits(d_tdivzstepv));
    param(U_SPAN, SP_ZV, fbits(d_zistepv));
/* the steps over 8 pixels and over one */
    param(U_SPAN, SP_S8, fbits(d_sdivzstepu * SEG_PIXELS));
    param(U_SPAN, SP_T8, fbits(d_tdivzstepu * SEG_PIXELS));
    param(U_SPAN, SP_Z8, fbits(d_zistepu * SEG_PIXELS));
    param(U_SPAN, SP_SU, fbits(d_sdivzstepu));
    param(U_SPAN, SP_TU, fbits(d_tdivzstepu));
    param(U_SPAN, SP_ZU, fbits(d_zistepu));
/* the clamps, the cache block, the screen */
    param(U_SPAN, SP_SADJ, (uint32_t)sadjust);
    param(U_SPAN, SP_TADJ, (uint32_t)tadjust);
    param(U_SPAN, SP_BBS, (uint32_t)bbextents);
    param(U_SPAN, SP_BBT, (uint32_t)bbextentt);
    param(U_SPAN, SP_CB, (uint32_t)cacheblock & ADDR_MASK);
    param(U_SPAN, SP_CW, (uint32_t)cachewidth);
    param(U_SPAN, SP_VB, (uint32_t)d_viewbuffer & ADDR_MASK);
    param(U_SPAN, SP_SW, (uint32_t)r_screenwidth);
/* each span: one write */
    do
    {
        ACC_SPAN = ((uint32_t)ps_span->count << SPAN_N_SHIFT) | ((uint32_t)ps_span->v << SPAN_V_SHIFT) | (uint32_t)ps_span->u;
        ps_span = ps_span->pnext;
    } while (ps_span != NULL);
}

/* a column of surface blocks */
static void blocks(uint32_t ui32_mip)
{
    param(U_BLK, BK_SRC, (uint32_t)pbasesource & ADDR_MASK);
    param(U_BLK, BK_DEST, (uint32_t)prowdestbase & ADDR_MASK);
    param(U_BLK, BK_LIGHT, (uint32_t)r_lightptr & ADDR_MASK);
    param(U_BLK, BK_LW, (uint32_t)r_lightwidth);
    param(U_BLK, BK_NV, (uint32_t)r_numvblocks);
    param(U_BLK, BK_STS, (uint32_t)sourcetstep);
    param(U_BLK, BK_SRB, (uint32_t)surfrowbytes);
    param(U_BLK, BK_SMAX, (uint32_t)r_sourcemax & ADDR_MASK);
    param(U_BLK, BK_SBACK, (uint32_t)r_stepback);
    param(U_BLK, BK_CMAP, (uint32_t)g_aui8_cmap & ADDR_MASK);
    param(U_BLK, BK_MIP, ui32_mip);
    cmd(K_GO | U_BLK, 0u);
/* the light pointer moves on as the software function leaves it */
    r_lightptr += r_lightwidth * r_numvblocks;
}

/* the four mips' block drawers (r_surf.c's table) */
void R_DrawSurfaceBlock8_mip0(void)
{
    if (unit_on(UB_BLK) == NO)
    {
/* the CPU draws it (and moves the light pointer on) */
        R_DrawSurfaceBlock8_mip0_sw();
    }
    else
    {
        blocks(MIP0);
    }
}

/* (as above) */
void R_DrawSurfaceBlock8_mip1(void)
{
    if (unit_on(UB_BLK) == NO)
    {
/* the CPU draws it (and moves the light pointer on) */
        R_DrawSurfaceBlock8_mip1_sw();
    }
    else
    {
        blocks(MIP1);
    }
}

/* (as above) */
void R_DrawSurfaceBlock8_mip2(void)
{
    if (unit_on(UB_BLK) == NO)
    {
/* the CPU draws it (and moves the light pointer on) */
        R_DrawSurfaceBlock8_mip2_sw();
    }
    else
    {
        blocks(MIP2);
    }
}

/* (as above) */
void R_DrawSurfaceBlock8_mip3(void)
{
    if (unit_on(UB_BLK) == NO)
    {
/* the CPU draws it (and moves the light pointer on) */
        R_DrawSurfaceBlock8_mip3_sw();
    }
    else
    {
        blocks(MIP3);
    }
}

/* a surface's z spans */
void D_DrawZSpans(espan_t *ps_span)
{
/* local variables */
    float f_zi;
    uint32_t ui32_zbase;

/* start values */
    f_zi = 0.0f;
    ui32_zbase = (uint32_t)d_pzbuffer & ADDR_MASK;
    if (unit_on(UB_Z) == NO)
    {
/* the CPU draws them (unit_on waited: the model unit's z cache is emptied before its next command) */
        D_DrawZSpans_sw(ps_span);
        ps_span = NULL;
    }
/* the step once; the z buffer's place and width when they changed */
    if (ps_span != NULL)
    {
        if ((ui32_zbase != g_ui32_zbase) || ((uint32_t)d_zwidth != g_ui32_zw))
        {
            g_ui32_zbase = ui32_zbase;
            g_ui32_zw = (uint32_t)d_zwidth;
            param(U_Z, ZS_ZBASE, g_ui32_zbase);
            param(U_Z, ZS_ZW, g_ui32_zw);
        }
        param(U_Z, ZS_STEP, (uint32_t)(int32_t)(d_zistepu * ZSTEP_SCALE));
    }
/* each span: its start (as the software computes it), count, v and u in one command */
    while (ps_span != NULL)
    {
        f_zi = d_ziorigin + ((float)ps_span->v * d_zistepv) + ((float)ps_span->u * d_zistepu);
        cmd(K_GO | U_Z | ((uint32_t)ps_span->count << ZS_N_SHIFT) | ((uint32_t)ps_span->v << ZS_V_SHIFT) |
            (uint32_t)ps_span->u, (uint32_t)(int32_t)(f_zi * ZSTEP_SCALE));
        ps_span = ps_span->pnext;
    }
}

/* a model triangle's spans */
void R_PolysetDrawSpans8_Opaque(lq_spanpackage_t *ps_pk)
{
/* the infrared goggles' table: drawn here */
    if ((unit_on(UB_POLY) == NO) ||
        (((r_newrefdef.rdflags & RDF_IRGOGGLES) != 0) && ((currententity->flags & RF_IR_VISIBLE) != 0)))
    {
        acc_sync();
        R_PolysetDrawSpans8_Opaque_sw(ps_pk);
    }
    else
    {
/* the CPU may have drawn into the z buffer: the unit's z cache is emptied first */
        if (g_i32_ztouched != NO)
        {
            cmd(K_FLUSH | U_POLY, 0u);
            g_i32_ztouched = NO;
        }
        param(U_POLY, PO_PK, (uint32_t)ps_pk & ADDR_MASK);
        param(U_POLY, PO_ASP, (uint32_t)d_aspancount);
        param(U_POLY, PO_ERR, (uint32_t)errorterm);
        param(U_POLY, PO_UP, (uint32_t)erroradjustup);
        param(U_POLY, PO_DOWN, (uint32_t)erroradjustdown);
        param(U_POLY, PO_EXTRA, (uint32_t)d_countextrastep);
        param(U_POLY, PO_BASE, (uint32_t)ubasestep);
        param(U_POLY, PO_ZS, (uint32_t)r_zistepx);
        param(U_POLY, PO_LS, (uint32_t)r_lstepx);
        param(U_POLY, PO_STW, (uint32_t)a_ststepxwhole);
        param(U_POLY, PO_SF, (uint32_t)a_sstepxfrac);
        param(U_POLY, PO_TF, (uint32_t)a_tstepxfrac);
        param(U_POLY, PO_SKW, (uint32_t)r_affinetridesc.skinwidth);
        cmd(K_GO | U_POLY, 0u);
    }
}
