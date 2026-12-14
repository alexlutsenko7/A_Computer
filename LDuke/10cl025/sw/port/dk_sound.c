/* dk_sound.c -- LDuke: the sound driver behind Apogee's mixer (replaces Chocolate Duke3D's audiolib/dsl.c) */
/* */
/* The mixer (audiolib/multivoc.c, unchanged) fills a ring of divisions and asks for the next one through */
/* its callback (MV_ServiceVoc). Here the 140 Hz tick interrupt takes samples from the division being */
/* played into the machine's sound FIFO (mono, 16 bits, SFX_RATE) until the FIFO holds FIFO_TARGET; at the */
/* end of a division the callback mixes the next. The playback rate is always SFX_RATE: the game asks for */
/* 44100 Hz, the mixer is told SFX_RATE (DSL_GetPlaybackRate) and pitches its voices for it. 8- or 16-bit, */
/* mono or stereo mixes are turned into mono 16 bits. The tick also runs the music's tasks (dk_task.c). */
/* DisableInterrupts / RestoreInterrupts (interrup.h) keep the tick out while the game changes the voices. */
#include <stdint.h>
#include <stddef.h>
/* the port; Apogee's driver interface */
#include "lduke.h"
#include "dsl.h"

/* the FIFO's size and how full the tick keeps it (36 ms at 11025 Hz) */
#define FIFO_SIZE 1024u
#define FIFO_TARGET 400u
/* a sample to the FIFO: 16 bits */
#define SAMPLE_MASK 0xFFFFu
/* an 8-bit sample's middle; 8 to 16 bits */
#define SAMPLE8_MID 128
#define SAMPLE8_SHIFT 8
/* bytes of a 16-bit sample, of a stereo pair */
#define BYTES16 2u
#define STEREO_PAIR 2u
/* a 16-bit sample's high byte */
#define HIGH_SHIFT 8
/* two samples averaged */
#define AVG_SHIFT 1
/* yes / no */
#define YES 1u
#define NO 0u

/* the error text of a code */
static int32_t g_i32_error = DSL_Ok;
/* the mixer's ring: its start, a division's bytes, the divisions, the format (STEREO, SIXTEEN_BIT) */
static uint8_t *g_pui8_ring = NULL;
static uint32_t g_ui32_div_bytes = 0;
static uint32_t g_ui32_divs = 0;
static uint32_t g_ui32_mode = 0;
/* the callback that mixes the next division */
static void (*g_pf_callback)(void) = NULL;
/* the division being played (the mixer's MV_MixPage), the next byte in it */
extern int MV_MixPage;
static uint32_t g_ui32_pos = 0;
/* playback running */
static volatile uint32_t g_ui32_running = NO;
/* interrupts off for the mixer: how deep, the state to give back */
static uint32_t g_ui32_depth = 0;
static uint32_t g_ui32_saved = 0;

/* a text for an error code */
char *DSL_ErrorString(int i_error)
{
/* local variables */
    char *pc_text;

/* start values */
    pc_text = "LDuke sound: error";
    if (i_error == DSL_Ok)
    {
        pc_text = "LDuke sound: ok";
    }
    else if (i_error == DSL_MixerActive)
    {
        pc_text = "LDuke sound: already playing";
    }
    else
    {
/* the rest have no text of their own */
        pc_text = "LDuke sound: error";
    }
    return pc_text;
}

/* nothing to set up: the FIFO is always there */
int DSL_Init(void)
{
    g_i32_error = DSL_Ok;
    return DSL_Ok;
}

/* the tick stops taking samples */
void DSL_StopPlayback(void)
{
    g_ui32_running = NO;
}

/* the same at the end */
void DSL_Shutdown(void)
{
    DSL_StopPlayback();
}

/* the rate the mixer mixes at */
unsigned DSL_GetPlaybackRate(void)
{
    return (unsigned)SFX_RATE;
}

/* start: the ring, its divisions, the format and the callback; the first division is played from its start */
int DSL_BeginBufferedPlayback(char *pc_start, int i_size, int i_divs, unsigned ui_rate, int i_mode,
                              void (*pf_callback)(void))
{
/* local variables */
    int i_result;

/* start values */
    i_result = DSL_Ok;
    (void)ui_rate;
    if (g_ui32_running != NO)
    {
        g_i32_error = DSL_MixerActive;
        i_result = DSL_Error;
    }
    else
    {
        g_pui8_ring = (uint8_t *)pc_start;
        g_ui32_divs = (uint32_t)i_divs;
        g_ui32_div_bytes = (uint32_t)i_size / (uint32_t)i_divs;
/* the format and the callback */
        g_ui32_mode = (uint32_t)i_mode;
        g_pf_callback = pf_callback;
        g_ui32_pos = 0;
        g_ui32_running = YES;
    }
    return i_result;
}

/* interrupts off (nested: the first call switches them off, the last restore on again) */
unsigned long DisableInterrupts(void)
{
/* local variables */
    uint32_t ui32_state;

/* start values */
    ui32_state = ints_off();
    if (g_ui32_depth == 0u)
    {
        g_ui32_saved = ui32_state;
    }
    g_ui32_depth++;
    return 0;
}

/* interrupts as they were before the first DisableInterrupts */
void RestoreInterrupts(unsigned long ul_flags)
{
    (void)ul_flags;
    if (g_ui32_depth > 0u)
    {
        g_ui32_depth--;
        if (g_ui32_depth == 0u)
        {
            ints_restore(g_ui32_saved);
        }
    }
}

/* the next sample of the division being played, as mono 16 bits */
static int32_t next_sample(void)
{
/* local variables */
    const uint8_t *pui8_at;
    uint32_t ui32_step;
    int32_t i32_left;
    int32_t i32_right;
    int32_t i32_sample;

/* start values: the division ran out: the next one mixed */
    if (g_ui32_pos >= g_ui32_div_bytes)
    {
        g_pf_callback();
        g_ui32_pos = 0;
    }
    pui8_at = g_pui8_ring + ((uint32_t)MV_MixPage * g_ui32_div_bytes) + g_ui32_pos;
    ui32_step = ((g_ui32_mode & SIXTEEN_BIT) != 0u) ? BYTES16 : 1u;
    i32_left = 0;
    i32_right = 0;
/* one sample of each channel */
    if ((g_ui32_mode & SIXTEEN_BIT) != 0u)
    {
        i32_left = (int16_t)((uint32_t)pui8_at[0] | ((uint32_t)pui8_at[1] << HIGH_SHIFT));
        i32_right = i32_left;
        if ((g_ui32_mode & STEREO) != 0u)
        {
            i32_right = (int16_t)((uint32_t)pui8_at[BYTES16] | ((uint32_t)pui8_at[BYTES16 + 1u] << HIGH_SHIFT));
        }
    }
    else
    {
/* 8 bits, unsigned around the middle */
        i32_left = ((int32_t)pui8_at[0] - SAMPLE8_MID) << SAMPLE8_SHIFT;
        i32_right = i32_left;
        if ((g_ui32_mode & STEREO) != 0u)
        {
            i32_right = ((int32_t)pui8_at[1] - SAMPLE8_MID) << SAMPLE8_SHIFT;
        }
    }
/* the bytes of one sample (both channels) */
    if ((g_ui32_mode & STEREO) != 0u)
    {
        ui32_step *= STEREO_PAIR;
    }
    g_ui32_pos += ui32_step;
    i32_sample = (i32_left + i32_right) >> AVG_SHIFT;
    return i32_sample;
}

/* the 140 Hz tick (from the interrupt): the tick acknowledged, the music's tasks, the FIFO topped up */
void sound_tick(void)
{
/* local variables */
    uint32_t ui32_free;

/* start values */
    IO_REG(R_TICK) = TICK_ON | TICK_CLEAR;
    ui32_free = IO_REG(R_SFX) & SFX_FREE_MASK;
/* the music (midi.c's task) and any other task */
    task_tick();
/* the mixer's samples, unless the game is changing its voices just now */
    if ((g_ui32_running != NO) && (g_ui32_depth == 0u))
    {
        while ((FIFO_SIZE - ui32_free) < FIFO_TARGET)
        {
            IO_REG(R_SFX) = (uint32_t)next_sample() & SAMPLE_MASK;
            ui32_free--;
        }
    }
}
