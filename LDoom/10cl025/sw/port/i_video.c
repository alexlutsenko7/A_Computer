/* i_video.c -- LDoom: Doom's video interface (i_video.h) for the L machine */
/* */
/* Replaces id's X11 i_video.c (not compiled). Doom draws into screens[0] (cached memory); */
/* I_FinishUpdate copies it into the frame buffer that is not shown (two in the SDRAM), draws */
/* the pad menu over it when that is open, and has the video show it from the next frame on. */
/* The video (rtl/dm_video.v) shows the 320 x 200 picture doubled, 640 x 400 in a 640 x 480 */
/* picture at 60 Hz, through a 256-entry palette. */
#include <stdint.h>
#include <string.h>
/* Doom's headers */
#include "doomdef.h"
#include "doomstat.h"
#include "v_video.h"
#include "i_system.h"
#include "i_video.h"
/* the port */
#include "ldoom.h"

/* palette entries, bytes of an entry, green's and blue's place in it; Doom's gamma levels */
#define PAL_ENTRIES 256u
#define PAL_RGB 3u
#define PAL_GREEN 1u
#define PAL_BLUE 2u
#define GAMMA_LEVELS 5
/* where red and green go in the register */
#define RED_SHIFT 16u
#define GREEN_SHIFT 8u
/* words of a screen */
#define SCR_WORDS (SCR_BYTES / 4u)
/* no */
#define NO 0u

/* the Print Screen block (uncached: the ESP32 reads it) */
#define SHOT_WORD(off) (*(volatile uint32_t *)(SDRAM_UNCACHED | SHOT_BASE | (off)))
#define SHOT_BYTE(off) (*(volatile uint8_t *)(SDRAM_UNCACHED | SHOT_BASE | (off)))
/* one (unsigned) */
#define ONE 1u

/* the frame shown (or about to be) */
static uint32_t g_ui32_shown = FB0_BASE;
/* the gamma tables (v_video.c) */
extern byte gammatable[GAMMA_LEVELS][PAL_ENTRIES];

/* the video is set up by the hardware; the text screen goes when the first frame comes */
void I_InitGraphics(void)
{
    g_ui32_shown = FB0_BASE;
}

/* nothing to shut down */
void I_ShutdownGraphics(void)
{
}

/* the palette: 256 x red, green, blue through the gamma table */
void I_SetPalette(byte *pui8_palette)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_red;
    uint32_t ui32_green;
/* an entry's colours */
    uint32_t ui32_blue;

/* start values */
    ui32_index = 0;
    ui32_red = 0;
    ui32_green = 0;
/* no colour yet */
    ui32_blue = 0;
/* entry by entry */
    for (ui32_index = 0; ui32_index < PAL_ENTRIES; ui32_index++)
    {
        ui32_red = gammatable[usegamma][pui8_palette[ui32_index * PAL_RGB]];
        ui32_green = gammatable[usegamma][pui8_palette[(ui32_index * PAL_RGB) + PAL_GREEN]];
/* through Doom's gamma table */
        ui32_blue = gammatable[usegamma][pui8_palette[(ui32_index * PAL_RGB) + PAL_BLUE]];
        IO_REG(R_PAL) = (ui32_index << PAL_INDEX_SHIFT) | (ui32_red << RED_SHIFT) | (ui32_green << GREEN_SHIFT) | ui32_blue;
/* the same for Print Screen */
        SHOT_BYTE(SHOT_PAL + (ui32_index * PAL_RGB)) = (uint8_t)ui32_red;
        SHOT_BYTE(SHOT_PAL + (ui32_index * PAL_RGB) + PAL_GREEN) = (uint8_t)ui32_green;
        SHOT_BYTE(SHOT_PAL + (ui32_index * PAL_RGB) + PAL_BLUE) = (uint8_t)ui32_blue;
    }
/* the block is valid */
    SHOT_WORD(0) = SHOT_MAGIC;
}

/* nothing: the whole frame goes out in I_FinishUpdate */
void I_UpdateNoBlit(void)
{
}

/* the frame: into the other frame buffer, the pad menu over it, shown from the next frame on */
void I_FinishUpdate(void)
{
/* local variables */
    uint32_t ui32_back;
    const uint32_t *pui32_src;
    uint32_t *pui32_dst;
/* the copy's index */
    uint32_t ui32_index;

/* start values */
    ui32_back = (g_ui32_shown == FB0_BASE) ? FB1_BASE : FB0_BASE;
    pui32_src = (const uint32_t *)screens[0];
    pui32_dst = (uint32_t *)ui32_back;
/* nothing copied yet */
    ui32_index = 0;
/* the game's picture from now on */
    con_enable(NO);
/* the frame buffer to write may still be the one on the screen: wait for the switch; Print */
/* Screen: the ESP32 reads the picture meanwhile */
    while (((IO_REG(R_VBASE) & VBASE_PENDING) != 0) || ((IO_REG(R_MCTL) & MCTL_HOLD) != 0))
    {
    }
    for (ui32_index = 0; ui32_index < SCR_WORDS; ui32_index++)
    {
        pui32_dst[ui32_index] = pui32_src[ui32_index];
    }
/* the LDoom menu over the picture */
    if (g_ui32_menu_open != NO)
    {
        menu_draw((uint8_t *)ui32_back);
    }
/* shown from the next frame start on */
    IO_REG(R_VBASE) = ui32_back;
    g_ui32_shown = ui32_back;
    SHOT_WORD(SHOT_FRAME) = ui32_back;
}

/* the screen as it is (the screen wipe takes it) */
void I_ReadScreen(byte *pui8_scr)
{
    memcpy(pui8_scr, screens[0], SCREENWIDTH * SCREENHEIGHT);
}
