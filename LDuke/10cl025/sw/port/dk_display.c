/* dk_display.c -- LDuke: the Build engine's platform layer (display.h): screen, palette, timer, keys */
/* */
/* Replaces Chocolate Duke3D's SDL display.c. The game always runs at 320 x 200 (the machine's picture): */
/* the engine draws into a buffer of its own in cached memory (the game draws the status bar only when it */
/* changes, so the picture must stay from frame to frame); _nextpage copies it into the frame buffer that */
/* is not shown (two in the SDRAM), draws the pad menu over it when that is open, and the video shows it */
/* from the next frame on (rtl/dk_video.v: doubled to 640 x 400 in 640 x 480 at 60 Hz, 256-entry palette). */
/* The timer: totalclock counts at the game's rate (120 Hz) from the machine's microsecond counter, */
/* advanced whenever the game samples it. Keys come from dk_input.c (PC scan codes to the game's */
/* keyhandler, as the DOS keyboard interrupt gave them). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* the engine's headers */
#include "platform.h"
#include "build.h"
#include "engine.h"
#include "display.h"
#include "draw.h"
#include "SDL.h"
/* the port */
#include "lduke.h"
/* the drawing unit (the copy into the frame shown) */
#include "dk_accel.h"

/* the game's screen */
#define DISP_W 320
#define DISP_H 200
/* palette entries; bytes of an entry as the engine gives it (blue, green, red, unused) and as kept */
#define PAL_ENTRIES 256u
#define PAL_BGRX 4u
#define PAL_RGB 3u
#define PAL_GREEN 1u
#define PAL_RED 2u
#define PAL_BLUE 2u
/* the engine's colours are 0 .. 63: to 0 .. 255 (the top bits repeated at the bottom) */
#define VGA_TO_8 2u
#define VGA_LOW 4u
/* where red and green go in the register */
#define RED_SHIFT 16u
#define GREEN_SHIFT 8u
/* words of a screen */
#define SCR_WORDS (SCR_BYTES / 4u)
/* the drawing buffer as the game draws it: past the data cache (the drawing unit writes it too) */
#define DRAW ((uint8_t *)(SDRAM_UNCACHED | (uint32_t)(uintptr_t)g_aui8_draw))
/* the timer: microseconds per second, the millisecond */
#define US_PER_S 1000000u
#define US_PER_MS 1000u
/* the 2D editor's colour depth (not used by the game) */
#define MODE_2D 0x3
/* a mode the engine may ask for: the one there is */
#define VALID_MODES 1
/* the Print Screen block (uncached: the ESP32 reads it) */
#define SHOT_WORD(off) (*(volatile uint32_t *)(SDRAM_UNCACHED | SHOT_BASE | (off)))
#define SHOT_BYTE(off) (*(volatile uint8_t *)(SDRAM_UNCACHED | SHOT_BASE | (off)))
/* yes / no */
#define YES 1
#define NO 0

/* the engine draws here (one screen; through SDRAM_UNCACHED: DRAW below; 32-byte aligned for the unit's copy) */
static uint8_t g_aui8_draw[SCR_BYTES] __attribute__((aligned(32)));
/* the palette as the game set it (red, green, blue, 0 .. 63), for Print Screen and the pad menu */
uint8_t g_aui8_palette[768];
/* the frame buffer shown (or about to be) */
static uint32_t g_ui32_shown = FB0_BASE;
/* the last key event for the game's keyhandler */
static uint32_t g_ui32_lastkey = 0;
/* the timer: ticks per second, the last sample (in ticks since the start), the user callback */
static int32_t g_i32_timer_hz = 0;
static uint64_t g_ui64_timer_last = 0;
static void (*g_pf_timer_callback)(void) = NULL;
/* the frame rate counter of the game's display (Chocolate Duke3D shows it) */
static uint32_t g_ui32_render_start = 0;

/* the engine's screen variables (display.c had them) */
int32_t xres = DISP_W;
int32_t yres = DISP_H;
int32_t bytesperline = DISP_W;
int32_t imageSize = 0;
int32_t maxpages = 1;
uint8_t *frameplace = NULL;
uint8_t *frameoffset = NULL;
uint8_t *screen = NULL;
uint8_t vesachecked = 0;
int32_t buffermode = 0;
int32_t origbuffermode = 0;
int32_t linearmode = 1;
uint8_t permanentupdate = 0;
uint8_t vgacompatible = 1;
int32_t total_render_time = 1;
int32_t total_rendered_frames = 0;
/* the SDL surface others refer to (there is none) */
SDL_Surface *surface = NULL;

/* the frame the game draws into */
uint8_t *display_frame(void)
{
    return DRAW;
}

/* the screen variables for 320 x 200 (after display.c's init_new_res_vars) */
static void new_mode(void)
{
/* local variables */
    int32_t i32_index;
    int32_t i32_line;

/* start values */
    i32_index = 0;
    i32_line = 0;
    xdim = DISP_W;
    ydim = DISP_H;
    xres = DISP_W;
    yres = DISP_H;
    bytesperline = DISP_W;
    imageSize = DISP_W * DISP_H;
    vesachecked = YES;
    vgacompatible = YES;
    linearmode = YES;
    qsetmode = DISP_H;
    activepage = 0;
    visualpage = 0;
    frameplace = DRAW;
    frameoffset = DRAW;
    moustat = YES;
/* the engine's lookups: a line's start, the horizon tables */
    for (i32_index = 0; i32_index <= DISP_H; i32_index++)
    {
        ylookup[i32_index] = i32_line;
        i32_line += bytesperline;
    }
    free(horizlookup);
    free(horizlookup2);
    horizlookup = (int32_t *)malloc((size_t)DISP_H * 4u * sizeof(int32_t));
    horizlookup2 = (int32_t *)malloc((size_t)DISP_H * 4u * sizeof(int32_t));
    horizycent = (DISP_H * 4) >> 1;
/* drawrooms recalculates its aspect */
    oxyaspect = -1;
    oxdimen = -1;
    oviewingrange = -1;
    setBytesPerLine(bytesperline);
    setview(0, 0, xdim - 1, ydim - 1);
    setbrightness(curbrightness, palette);
    if (searchx < 0)
    {
        searchx = halfxdimen;
        searchy = ydimen >> 1;
    }
}

/* start-up: nothing to set up (the video runs; the text screen shows the messages) */
void _platform_init(int i_argc, char **ppc_argv, const char *pc_title, const char *pc_icon)
{
    (void)i_argc;
    (void)ppc_argv;
    (void)pc_title;
    (void)pc_icon;
    srand((unsigned)IO_REG(R_USEC));
    Setup_UnstableNetworking();
}

/* the game's mode: always 320 x 200 */
int _setgamemode(uint8_t ui8_option, int32_t i32_xdim, int32_t i32_ydim)
{
    (void)ui8_option;
    (void)i32_xdim;
    (void)i32_ydim;
    getvalidvesamodes();
    new_mode();
    qsetmode = DISP_H;
    g_ui32_render_start = (uint32_t)(time_us() / US_PER_MS);
    return 0;
}

/* the modes there are: one */
void getvalidvesamodes(void)
{
    validmodecnt = VALID_MODES;
    validmodexdim[0] = DISP_W;
    validmodeydim[0] = DISP_H;
}

/* text mode (leaving the game): the text screen again */
void setvmode(int i_mode)
{
    if (i_mode == MODE_2D)
    {
        con_enable(YES);
    }
}

/* the palette: 256 x (blue, green, red, unused), 0 .. 63 each */
int VBE_setPalette(uint8_t *pui8_pal)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_red;
    uint32_t ui32_green;
    uint32_t ui32_blue;

/* start values */
    ui32_index = 0;
    ui32_red = 0;
    ui32_green = 0;
    ui32_blue = 0;
    for (ui32_index = 0; ui32_index < PAL_ENTRIES; ui32_index++)
    {
        ui32_blue = pui8_pal[ui32_index * PAL_BGRX];
        ui32_green = pui8_pal[(ui32_index * PAL_BGRX) + PAL_GREEN];
        ui32_red = pui8_pal[(ui32_index * PAL_BGRX) + PAL_RED];
/* kept as the game gave it */
        g_aui8_palette[ui32_index * PAL_RGB] = (uint8_t)ui32_red;
        g_aui8_palette[(ui32_index * PAL_RGB) + PAL_GREEN] = (uint8_t)ui32_green;
        g_aui8_palette[(ui32_index * PAL_RGB) + PAL_BLUE] = (uint8_t)ui32_blue;
/* 0 .. 63 to 0 .. 255 */
        ui32_red = (ui32_red << VGA_TO_8) | (ui32_red >> VGA_LOW);
        ui32_green = (ui32_green << VGA_TO_8) | (ui32_green >> VGA_LOW);
        ui32_blue = (ui32_blue << VGA_TO_8) | (ui32_blue >> VGA_LOW);
        IO_REG(R_PAL) = (ui32_index << PAL_INDEX_SHIFT) | (ui32_red << RED_SHIFT) | (ui32_green << GREEN_SHIFT) | ui32_blue;
/* the same for Print Screen */
        SHOT_BYTE(SHOT_PAL + (ui32_index * PAL_RGB)) = (uint8_t)ui32_red;
        SHOT_BYTE(SHOT_PAL + (ui32_index * PAL_RGB) + PAL_GREEN) = (uint8_t)ui32_green;
        SHOT_BYTE(SHOT_PAL + (ui32_index * PAL_RGB) + PAL_BLUE) = (uint8_t)ui32_blue;
    }
/* the block is valid */
    SHOT_WORD(0) = SHOT_MAGIC;
    return YES;
}

/* the palette read back, in the engine's format */
int VBE_getPalette(int32_t i32_start, int32_t i32_num, uint8_t *pui8_pal)
{
/* local variables */
    int32_t i32_index;
    uint32_t ui32_at;

/* start values */
    i32_index = 0;
    ui32_at = 0;
    for (i32_index = i32_start; i32_index < (i32_start + i32_num); i32_index++)
    {
        ui32_at = (uint32_t)i32_index * PAL_RGB;
        pui8_pal[(uint32_t)i32_index * PAL_BGRX] = g_aui8_palette[ui32_at + PAL_BLUE];
        pui8_pal[((uint32_t)i32_index * PAL_BGRX) + PAL_GREEN] = g_aui8_palette[ui32_at + PAL_GREEN];
/* red, then the unused byte */
        pui8_pal[((uint32_t)i32_index * PAL_BGRX) + PAL_RED] = g_aui8_palette[ui32_at];
        pui8_pal[((uint32_t)i32_index * PAL_BGRX) + PAL_RGB] = 0;
    }
    return YES;
}

/* the picture: into the other frame buffer, the pad menu over it, shown from the next frame on */
void _nextpage(void)
{
/* local variables */
    uint32_t ui32_back;
    const uint32_t *pui32_src;
    uint32_t *pui32_dst;
    uint32_t ui32_index;
    uint32_t ui32_now;

/* start values */
    ui32_back = (g_ui32_shown == FB0_BASE) ? FB1_BASE : FB0_BASE;
    pui32_src = (const uint32_t *)DRAW;
    pui32_dst = (uint32_t *)(SDRAM_UNCACHED | ui32_back);
    ui32_index = 0;
    ui32_now = 0;
/* the keys first (as display.c's SDL events) */
    _handle_events();
/* the game's picture from now on */
    con_enable(NO);
/* the frame buffer to write may still be the one on the screen: wait for the switch; Print Screen: the */
/* ESP32 reads the picture meanwhile */
    while (((IO_REG(R_VBASE) & VBASE_PENDING) != 0u) || ((IO_REG(R_MCTL) & MCTL_HOLD) != 0u))
    {
    }
/* the picture into it: by the drawing unit (it waits until the copy is in the SDRAM), else by the CPU */
    if (g_ui32_dk_units != 0u)
    {
        acc_copy((uint32_t)(uintptr_t)g_aui8_draw, ui32_back, SCR_BYTES);
    }
    else
    {
        for (ui32_index = 0; ui32_index < SCR_WORDS; ui32_index++)
        {
            pui32_dst[ui32_index] = pui32_src[ui32_index];
        }
    }
/* the LDuke menu over the picture */
    if (g_ui32_menu_open != NO)
    {
        menu_draw((uint8_t *)pui32_dst);
    }
/* shown from the next frame start on */
    IO_REG(R_VBASE) = ui32_back;
    g_ui32_shown = ui32_back;
    SHOT_WORD(SHOT_FRAME) = ui32_back;
/* the frame rate counter */
    ui32_now = (uint32_t)(time_us() / US_PER_MS);
    total_render_time = (int32_t)(ui32_now - g_ui32_render_start);
    if (total_render_time > (int32_t)US_PER_MS)
    {
        total_rendered_frames = 0;
        total_render_time = 1;
        g_ui32_render_start = ui32_now;
    }
    total_rendered_frames++;
/* a chosen cheat code: one key step a shown frame, so the game's cheats() sees each key held for a whole */
/* frame (the game calls _handle_events many times a frame) */
    if (g_ui32_menu_open == NO)
    {
        menu_type_step();
    }
}

/* (a part of the screen: the whole goes out in _nextpage) */
void _updateScreenRect(int32_t i32_x, int32_t i32_y, int32_t i32_w, int32_t i32_h)
{
    (void)i32_x;
    (void)i32_y;
    (void)i32_w;
    (void)i32_h;
}

/* the keys and pads (the SDL events of display.c) */
void _handle_events(void)
{
    input_poll();
}

/* waiting: the keys */
void _idle(void)
{
    _handle_events();
}

/* the screen's memory */
void *_getVideoBase(void)
{
    return DRAW;
}

/* (display.c: the same) */
void *get_framebuffer(void)
{
    return DRAW;
}

/* nothing to end */
void _uninitengine(void)
{
}

/* the keyboard: set up by the machine */
void initkeys(void)
{
}

/* (nothing to end) */
void uninitkeys(void)
{
}

/* a key event for the game: the scan code, +128 when let go (dk_input.c sets it, keyhandler reads it) */
void display_setkey(uint32_t ui32_code)
{
    g_ui32_lastkey = ui32_code;
}

/* the last key event */
uint8_t _readlastkeyhit(void)
{
    return (uint8_t)g_ui32_lastkey;
}

/* no mouse */
int setupmouse(void)
{
    moustat = YES;
    return YES;
}

/* (it never moves) */
void readmousexy(short *pi16_x, short *pi16_y)
{
    if (pi16_x != NULL)
    {
        *pi16_x = 0;
    }
    if (pi16_y != NULL)
    {
        *pi16_y = 0;
    }
}

/* (no buttons) */
void readmousebstatus(short *pi16_buttons)
{
    if (pi16_buttons != NULL)
    {
        *pi16_buttons = 0;
    }
}

/* no SDL joystick: the pads come as keys (dk_input.c) */
void _joystick_init(void)
{
}

/* (nothing to end) */
void _joystick_deinit(void)
{
}

/* (nothing read) */
int _joystick_update(void)
{
    return 0;
}

/* (centred) */
int _joystick_axis(int i_axis)
{
    (void)i_axis;
    return 0;
}

/* (centred) */
int _joystick_hat(int i_hat)
{
    (void)i_hat;
    return 0;
}

/* (not pressed) */
int _joystick_button(int i_button)
{
    (void)i_button;
    return 0;
}

/* a pixel read */
uint8_t readpixel(uint8_t *pui8_at)
{
    return *pui8_at;
}

/* a pixel written */
void drawpixel(uint8_t *pui8_at, uint8_t ui8_pixel)
{
    *pui8_at = ui8_pixel;
}

/* the 2D editor's drawing (Build's map editor, not in the game): nothing */
void setcolor16(uint8_t ui8_colour)
{
    (void)ui8_colour;
}

/* (nothing) */
void drawpixel16(int32_t i32_offset)
{
    (void)i32_offset;
}

/* (nothing) */
void fillscreen16(int32_t i32_offset, int32_t i32_colour, int32_t i32_size)
{
    (void)i32_offset;
    (void)i32_colour;
    (void)i32_size;
}

/* (nothing) */
void drawline16(int32_t i32_x1, int32_t i32_y1, int32_t i32_x2, int32_t i32_y2, uint8_t ui8_colour)
{
    (void)i32_x1;
    (void)i32_y1;
    (void)i32_x2;
    (void)i32_y2;
    (void)ui8_colour;
}

/* (nothing) */
void clear2dscreen(void)
{
}

/* the game's own screenshot key: the machine's Print Screen does it (the ESP32 saves SCRNnnnn.BMP) */
int screencapture(char *pc_name, uint8_t ui8_inverse)
{
    (void)pc_name;
    (void)ui8_inverse;
    return 0;
}

/* (window mode: there is only the screen) */
void fullscreen_toggle_and_change_driver(void)
{
}

/* the timer's ticks since the start, at ui32_hz */
static uint64_t ticks_at(int32_t i32_hz)
{
    return (time_us() * (uint64_t)i32_hz) / US_PER_S;
}

/* a function called for every timer tick */
void (*installusertimercallback(void (*pf_callback)(void)))(void)
{
/* local variables */
    void (*pf_old)(void);

/* start values */
    pf_old = g_pf_timer_callback;
    g_pf_timer_callback = pf_callback;
    return pf_old;
}

/* the timer at the game's rate */
int inittimer(int i_hz)
{
    if (g_i32_timer_hz == 0)
    {
        g_i32_timer_hz = i_hz;
        g_ui64_timer_last = ticks_at(i_hz);
        g_pf_timer_callback = NULL;
    }
    return 0;
}

/* the timer stops */
void uninittimer(void)
{
    g_i32_timer_hz = 0;
}

/* totalclock brought up to date (the ticks since the last sample) */
void sampletimer(void)
{
/* local variables */
    uint64_t ui64_now;
    int32_t i32_ticks;

/* start values */
    ui64_now = 0;
    i32_ticks = 0;
    if (g_i32_timer_hz != 0)
    {
        ui64_now = ticks_at(g_i32_timer_hz);
        i32_ticks = (int32_t)(ui64_now - g_ui64_timer_last);
        if (i32_ticks > 0)
        {
            totalclock += i32_ticks;
            g_ui64_timer_last = ui64_now;
        }
/* the callback once per tick */
        while ((g_pf_timer_callback != NULL) && (i32_ticks > 0))
        {
            g_pf_timer_callback();
            i32_ticks--;
        }
    }
}

/* milliseconds since the start */
uint32_t getticks(void)
{
    return (uint32_t)(time_us() / US_PER_MS);
}

/* the timer's rate */
int gettimerfreq(void)
{
    return g_i32_timer_hz;
}

/* the platform's clock: milliseconds (display.c's) */
int TIMER_GetPlatformTicksInOneSecond(int64_t *pi64_ticks)
{
    *pi64_ticks = (int64_t)US_PER_MS;
    return YES;
}

/* (now) */
void TIMER_GetPlatformTicks(int64_t *pi64_ticks)
{
    *pi64_ticks = (int64_t)(time_us() / US_PER_MS);
}
