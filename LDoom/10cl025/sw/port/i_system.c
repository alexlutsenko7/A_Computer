/* i_system.c -- LDoom: Doom's system interface (i_system.h) for the L machine */
/* */
/* Replaces id's Linux i_system.c (not compiled). Zone memory = a fixed SDRAM area, the time from */
/* the machine's microsecond counter, errors on the text screen (ldoom_con.c), quitting starts */
/* the program again (the machine has no operating system to go back to). */
/* Doom's interface keeps its own types (int, byte, char *): its headers declare them. */
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
/* Doom's headers */
#include "doomdef.h"
#include "m_misc.h"
#include "i_video.h"
#include "i_sound.h"
#include "d_net.h"
#include "g_game.h"
#include "i_system.h"
/* the port */
#include "ldoom.h"

/* Doom's tic rate as a 64-bit factor; microseconds per second */
#define TICS_PER_S 35ull
#define US_PER_S 1000000ull
/* the error text's length */
#define ERROR_LEN 256
/* Doom's setting "mb_used" (zone size in MB; LDoom's zone is fixed): its default */
#define MB_USED_DEFAULT 8
/* one (unsigned) */
#define ONE 1u

/* the empty command */
static ticcmd_t g_s_emptycmd;
/* the start of the time base */
static uint64_t g_ui64_base = 0;
/* an error is being shown (an error while shutting down does not recurse) */
static uint32_t g_ui32_in_error = 0;
/* the CPU waits here for the restart it asked for */
static volatile uint32_t g_ui32_halt = ONE;

/* Doom's settings file names this variable (m_misc.c) */
int mb_used = MB_USED_DEFAULT;
/* demo recording (g_game.c) */
extern boolean demorecording;

/* force feedback: none */
void I_Tactile(int i32_on, int i32_off, int i32_total)
{
    (void)i32_on;
    (void)i32_off;
/* the arguments are not used */
    (void)i32_total;
}

/* the empty command every tic starts from */
ticcmd_t *I_BaseTiccmd(void)
{
    return &g_s_emptycmd;
}

/* the zone's size (some code asks for it) */
int I_GetHeapSize(void)
{
    return (int)ZONE_SIZE;
}

/* the zone: a fixed area of the SDRAM */
byte *I_ZoneBase(int *pi32_size)
{
    *pi32_size = (int)ZONE_SIZE;
    return (byte *)ZONE_BASE;
}

/* the time in tics (1/35 s) since the first call */
int I_GetTime(void)
{
/* local variables */
    uint64_t ui64_now;
    int32_t i32_tics;

/* start values */
    ui64_now = time_us();
    if (g_ui64_base == 0)
    {
        g_ui64_base = ui64_now;
    }
/* 35 tics a second since the first call */
    i32_tics = (int32_t)(((ui64_now - g_ui64_base) * TICS_PER_S) / US_PER_S);
    return (int)i32_tics;
}

/* start of a frame: the input */
void I_StartFrame(void)
{
    input_poll();
}

/* start of a tic: the input */
void I_StartTic(void)
{
    input_poll();
}

/* the machine's state set up */
void I_Init(void)
{
    I_InitSound();
}

/* quit: the settings saved, the program starts again (back to the title screen) */
void I_Quit(void)
{
    D_QuitNetGame();
    I_ShutdownSound();
/* Doom's own shutting down, then the settings are saved */
    I_ShutdownMusic();
    M_SaveDefaults();
    I_ShutdownGraphics();
/* the CPU starts again from the boot ROM */
    IO_REG(R_CTRL) = CTRL_RESTART;
/* the CPU starts again from the boot ROM */
    while (g_ui32_halt == ONE)
    {
    }
}

/* wait count 70ths of a second */
void I_WaitVBL(int i32_count)
{
/* local variables */
    uint64_t ui64_until;

/* start values: 1/70 s each */
    ui64_until = time_us() + (((uint64_t)i32_count * US_PER_S) / (TICS_PER_S + TICS_PER_S));
    while (time_us() < ui64_until)
    {
    }
}

/* disk icon: none */
void I_BeginRead(void)
{
}

/* disk icon: none */
void I_EndRead(void)
{
}

/* memory for the screens */
byte *I_AllocLow(int i32_length)
{
/* local variables */
    byte *pui8_mem;

/* start values */
    pui8_mem = (byte *)malloc((size_t)i32_length);
    if (pui8_mem == NULL)
    {
        I_Error("I_AllocLow: no memory for %d bytes", i32_length);
    }
/* the screens start black */
    memset(pui8_mem, 0, (size_t)i32_length);
    return pui8_mem;
}

/* an error: the message on the screen, wait for a key, start again */
void I_Error(char *pc_error, ...)
{
/* local variables */
    char ac_text[ERROR_LEN];
    va_list s_args;

/* start values */
    va_start(s_args, pc_error);
    vsnprintf(ac_text, sizeof(ac_text), pc_error, s_args);
    va_end(s_args);
/* for the debug output */
    fprintf(stderr, "Error: %s\n", ac_text);
    if (g_ui32_in_error == 0)
    {
        g_ui32_in_error = ONE;
/* once: an error while shutting down must not come back here */
        if (demorecording)
        {
            G_CheckDemoStatus();
        }
        D_QuitNetGame();
/* the picture stops */
        I_ShutdownGraphics();
    }
/* the message stays until a key is pressed */
    con_fatal(ac_text);
}
