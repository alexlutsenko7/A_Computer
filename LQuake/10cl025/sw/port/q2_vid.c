/* q2_vid.c -- LQuake: the software renderer's window functions (SWimp_*): three frames, the palette */
/* */
/* The renderer draws straight into one of three frames (320 x 240 bytes, FRAME0_BASE ..; written through */
/* SDRAM_UNCACHED: the drawing units write into it too). At the frame's end the units are waited for, the */
/* frame is handed to the video (R_VBASE, taken at the end of a screen picture) and the next frame is drawn */
/* into the third one: neither the one shown nor the one waiting, after the one waiting was taken. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "ref_soft/r_local.h"
#include "lquake.h"

/* the frames */
#define FRAMES 3
/* the picture */
#define PIC_W 320
#define PIC_H 240
/* the palette: entries, bytes per entry in Quake II's palette (red, green, blue, unused) */
#define PAL_ENTRIES 256
#define PAL_STRIDE 4
#define PAL_INDEX_SHIFT 24
#define RED_SHIFT 16
#define GREEN_SHIFT 8
#define PAL_G 1
#define PAL_B 2
/* a colour's parts (0xRRGGBB) */
#define COLOUR_MASK 0xFFu
/* the Print Screen block (uncached: the ESP32 reads it); bytes per palette entry in it, green's and blue's place */
#define SHOT_WORD(off) (*(volatile uint32_t *)(SDRAM_UNCACHED | SHOT_BASE | (off)))
#define SHOT_BYTE(off) (*(volatile uint8_t *)(SDRAM_UNCACHED | SHOT_BASE | (off)))
#define SHOT_RGB 3u
#define SHOT_G 1u
#define SHOT_B 2u
/* yes / no */
#define YES 1
#define NO 0

/* the three frames' addresses */
static const uint32_t g_aui32_frames[FRAMES] = { FRAME0_BASE, FRAME1_BASE, FRAME2_BASE };
/* the video's palette as set (0xRRGGBB each) */
static uint32_t g_aui32_pal[PAL_ENTRIES];
/* the frame being drawn, the frame handed to the video last */
static int32_t g_i32_draw = 0;
static uint32_t g_ui32_shown = FRAME0_BASE;

/* one palette entry (0xRRGGBB) into the video's palette, and remembered */
void pal_set(uint32_t ui32_index, uint32_t ui32_rgb)
{
    IO_REG(R_PAL) = (ui32_index << PAL_INDEX_SHIFT) | ui32_rgb;
    g_aui32_pal[ui32_index] = ui32_rgb;
/* and for Print Screen */
    SHOT_BYTE(SHOT_PAL + (ui32_index * SHOT_RGB)) = (uint8_t)(ui32_rgb >> RED_SHIFT);
    SHOT_BYTE(SHOT_PAL + (ui32_index * SHOT_RGB) + SHOT_G) = (uint8_t)(ui32_rgb >> GREEN_SHIFT);
    SHOT_BYTE(SHOT_PAL + (ui32_index * SHOT_RGB) + SHOT_B) = (uint8_t)ui32_rgb;
}

/* the picture on the screen (its SDRAM address) for Print Screen */
void shot_frame(uint32_t ui32_frame)
{
    SHOT_WORD(SHOT_FRAME) = ui32_frame;
    SHOT_WORD(0) = SHOT_MAGIC;
}

/* the palette entry nearest to a colour (0xRRGGBB) */
uint8_t pal_nearest(uint32_t ui32_rgb)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_best;
    uint32_t ui32_dist;
/* the best distance, the parts' differences */
    uint32_t ui32_best_dist;
    int32_t i32_dr;
    int32_t i32_dg;
    int32_t i32_db;

/* start values */
    ui32_index = 0;
    ui32_best = 0;
    ui32_dist = 0;
/* none yet */
    ui32_best_dist = UINT32_MAX;
    i32_dr = 0;
    i32_dg = 0;
    i32_db = 0;
    for (ui32_index = 0; ui32_index < PAL_ENTRIES; ui32_index++)
    {
        i32_dr = (int32_t)((g_aui32_pal[ui32_index] >> RED_SHIFT) & COLOUR_MASK) - (int32_t)((ui32_rgb >> RED_SHIFT) & COLOUR_MASK);
        i32_dg = (int32_t)((g_aui32_pal[ui32_index] >> GREEN_SHIFT) & COLOUR_MASK) - (int32_t)((ui32_rgb >> GREEN_SHIFT) & COLOUR_MASK);
/* blue, then the squared distance */
        i32_db = (int32_t)(g_aui32_pal[ui32_index] & COLOUR_MASK) - (int32_t)(ui32_rgb & COLOUR_MASK);
        ui32_dist = (uint32_t)((i32_dr * i32_dr) + (i32_dg * i32_dg) + (i32_db * i32_db));
        if (ui32_dist < ui32_best_dist)
        {
/* nearer */
            ui32_best_dist = ui32_dist;
            ui32_best = ui32_index;
        }
    }
    return (uint8_t)ui32_best;
}

/* the game's picture handed to the video last (through SDRAM_UNCACHED) */
uint8_t *vid_shown(void)
{
/* local variables */
    uint8_t *pui8_frame;

/* start values */
    pui8_frame = (uint8_t *)(SDRAM_UNCACHED | g_ui32_shown);
    return pui8_frame;
}

/* the units' work done (q2_accel.c) */
void acc_sync(void);

/* nothing at a frame's start */
void SWimp_BeginFrame(float f_camera_separation)
{
    (void)f_camera_separation;
}

/* the frame drawn is shown; the next one is drawn into the third frame */
void SWimp_EndFrame(void)
{
/* the units' pixels in, the start-up text off, the LQuake menu over the picture */
    acc_sync();
    con_enable(NO);
    cheat_draw((uint8_t *)vid.buffer);
/* the frame handed before must be taken (else the third one may still be on the screen); Print Screen: */
/* wait while the ESP32 reads the picture on the screen */
    while (((IO_REG(R_VBASE) & VBASE_PENDING) != 0u) || ((IO_REG(R_MCTL) & MCTL_HOLD) != 0u))
    {
    }
    IO_REG(R_VBASE) = g_aui32_frames[g_i32_draw];
    g_ui32_shown = g_aui32_frames[g_i32_draw];
    shot_frame(g_ui32_shown);
    g_i32_draw = (g_i32_draw + 1) % FRAMES;
    vid.buffer = (pixel_t *)(SDRAM_UNCACHED | g_aui32_frames[g_i32_draw]);
/* a loading that just ended: its size remembered */
    load_frame();
}

/* nothing to set up */
int SWimp_Init(void *p_instance, void *p_wndproc)
{
    (void)p_instance;
    (void)p_wndproc;
    return YES;
}

/* the palette (Quake II's, or the one it keeps) into the video's */
void SWimp_SetPalette(const unsigned char *pui8_palette)
{
/* local variables */
    int32_t i32_index;

/* start values */
    i32_index = 0;
    if (pui8_palette == NULL)
    {
        pui8_palette = (const unsigned char *)sw_state.currentpalette;
    }
    for (i32_index = 0; i32_index < PAL_ENTRIES; i32_index++)
    {
        pal_set((uint32_t)i32_index, ((uint32_t)pui8_palette[i32_index * PAL_STRIDE] << RED_SHIFT) |
                ((uint32_t)pui8_palette[(i32_index * PAL_STRIDE) + PAL_G] << GREEN_SHIFT) |
                (uint32_t)pui8_palette[(i32_index * PAL_STRIDE) + PAL_B]);
    }
}

/* nothing to shut down */
void SWimp_Shutdown(void)
{
}

/* the one mode: 320 x 240, drawn into the first frame */
rserr_t SWimp_SetMode(int *pi_width, int *pi_height, int i_mode, qboolean b_fullscreen)
{
    (void)i_mode;
    (void)b_fullscreen;
    *pi_width = PIC_W;
    *pi_height = PIC_H;
    ri.Vid_NewWindow(PIC_W, PIC_H);
    vid.rowbytes = PIC_W;
    g_i32_draw = 0;
    vid.buffer = (pixel_t *)(SDRAM_UNCACHED | g_aui32_frames[g_i32_draw]);
    return rserr_ok;
}

/* no windows */
void SWimp_AppActivate(qboolean b_active)
{
    (void)b_active;
}
