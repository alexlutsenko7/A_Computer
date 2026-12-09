/* ldoom_sound.c -- LDoom: Doom's sound effects (i_sound.h) and the 140 Hz tick */
/* */
/* Replaces id's Linux i_sound.c (not compiled). The effects (the WAD's DS* lumps, 8-bit, mostly */
/* 11025 Hz) are mixed here into one 16-bit mono stream at 11025 Hz and written into the machine's */
/* sample FIFO (R_SFX); the FPGA plays it and adds the OPL2's music (rtl/dm_audio.v). */
/* The mixing runs in the 140 Hz tick interrupt, so the sound does not depend on the frame rate: */
/* each tick fills the FIFO up to FIFO_TARGET samples (36 ms). The tick also steps the music */
/* (ldoom_music.c, MUS ticks are 140 Hz too). Doom's calls change the channels with the */
/* interrupt off. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
/* Doom's headers */
#include "doomdef.h"
#include "doomstat.h"
#include "sounds.h"
#include "w_wad.h"
#include "z_zone.h"
#include "i_system.h"
#include "i_sound.h"
/* the port */
#include "ldoom.h"

/* channels mixed at once */
#define CHANNELS 8
/* the FIFO's size and how full the tick keeps it */
#define FIFO_SIZE 1024u
#define FIFO_TARGET 400u
/* the DMX sound lump: header (format, rate, length), the padding at both ends */
#define DMX_HEADER 8u
#define DMX_RATE 2u
#define DMX_LEN 4u
#define DMX_PAD 16u
/* 16.16 positions; the pitch's middle and its steps per octave */
#define FRAC 16
#define FRAC_ONE 65536.0
#define PITCH_NORM 128
#define PITCH_OCTAVE 64.0
#define PITCHES 256
/* an 8-bit sample's middle; Doom's volume range 0..15 to 0..127; the mix's shift */
#define SAMPLE_MID 128
#define VOL_SCALE 8
#define VOL_MAX 127
#define MIX_SHIFT 1
#define SAMPLE_MAX 32767
#define SAMPLE_MIN (-32768)
/* the 16-bit sample's mask */
#define SAMPLE_MASK 0xFFFFu
/* the lump name: "ds" + the effect's name */
#define LUMP_NAME_LEN 16
/* no channel / handle */
#define NONE (-1)
/* one (unsigned) */
#define ONE 1u
/* one */
#define ONE_I 1

/* a channel: the samples, where it is (16.16), the step, the volume, the handle, the effect */
typedef struct
{
    const uint8_t *pui8_data;
    uint32_t ui32_end;
    uint32_t ui32_pos;
/* the end, the position and the step (16.16) */
    uint32_t ui32_step;
    int32_t i32_vol;
    int32_t i32_handle;
/* the volume */
    int32_t i32_id;
/* the volume, the handle, the effect */
} channel_t;

/* the effects' samples (start after the padding) and lengths, their rates */
static const uint8_t *g_apui8_sfx[NUMSFX];
static uint32_t g_aui32_len[NUMSFX];
static uint32_t g_aui32_rate[NUMSFX];
/* the pitch steps (16.16), the channels */
static uint32_t g_aui32_pitch[PITCHES];
static channel_t g_as_chan[CHANNELS];
/* the next handle; the mixing has started */
static int32_t g_i32_next_handle = ONE_I;
static uint32_t g_ui32_running = 0;

/* the Linux version's sound server's name: Doom's settings list names it (m_misc.c) */
char *sndserver_filename = "sndserver";

/* Doom's channel count (s_sound.c; the settings' "snd_channels") */
extern int numChannels;
/* Doom's sound volume (s_sound.c) */
extern int snd_SfxVolume;

/* one effect's lump read (its samples, its rate) */
static void load_sfx(int32_t i32_id)
{
/* local variables */
    char ac_name[LUMP_NAME_LEN];
    int32_t i32_lump;
    const uint8_t *pui8_lump;
/* the lump */
    uint32_t ui32_size;
    uint32_t ui32_len;
    uint16_t ui16_rate;

/* start values */
    i32_lump = 0;
    ui16_rate = 0;
    pui8_lump = NULL;
/* nothing read yet */
    ui32_size = 0;
    ui32_len = 0;
    snprintf(ac_name, sizeof(ac_name), "ds%s", S_sfx[i32_id].name);
/* the lump "ds" + the name */
    i32_lump = W_CheckNumForName(ac_name);
/* a WAD may not have every effect (the shareware has no Doom II monsters) */
    if (i32_lump >= 0)
    {
        pui8_lump = (const uint8_t *)W_CacheLumpNum(i32_lump, PU_STATIC);
        ui32_size = (uint32_t)W_LumpLength(i32_lump);
/* the header's length (not always right: the lump's own length wins) */
        memcpy(&ui32_len, pui8_lump + DMX_LEN, sizeof(ui32_len));
        if (ui32_len > (ui32_size - DMX_HEADER))
        {
            ui32_len = ui32_size - DMX_HEADER;
        }
/* the padding at both ends is not played */
        if (ui32_len > (DMX_PAD + DMX_PAD))
        {
            g_apui8_sfx[i32_id] = pui8_lump + DMX_HEADER + DMX_PAD;
            g_aui32_len[i32_id] = ui32_len - DMX_PAD - DMX_PAD;
        }
/* the sample rate */
        memcpy(&ui16_rate, pui8_lump + DMX_RATE, sizeof(ui16_rate));
        g_aui32_rate[i32_id] = ui16_rate;
        S_sfx[i32_id].data = (void *)pui8_lump;
    }
}

/* the sound set up: every effect read, the pitch table, the tick interrupt on */
void I_InitSound(void)
{
/* local variables */
    int32_t i32_id;
    int32_t i32_link;

/* start values */
    i32_id = 0;
    i32_link = 0;
    memset(g_as_chan, 0, sizeof(g_as_chan));
/* channels free */
    printf("I_InitSound: effects and music (OPL2)\n");
/* the pitch: two to the (pitch - 128) / 64 (once, in software floating point) */
    for (i32_id = 0; i32_id < PITCHES; i32_id++)
    {
        g_aui32_pitch[i32_id] = (uint32_t)(pow(2.0, (double)(i32_id - PITCH_NORM) / PITCH_OCTAVE) * FRAC_ONE);
    }
/* the effects; a linked one plays its link's samples */
    for (i32_id = ONE_I; i32_id < NUMSFX; i32_id++)
    {
        if (S_sfx[i32_id].link == NULL)
        {
            load_sfx(i32_id);
        }
    }
/* linked effects take their link's samples */
    for (i32_id = ONE_I; i32_id < NUMSFX; i32_id++)
    {
        if (S_sfx[i32_id].link != NULL)
        {
            i32_link = (int32_t)(S_sfx[i32_id].link - S_sfx);
/* the link's index */
            g_apui8_sfx[i32_id] = g_apui8_sfx[i32_link];
/* the same samples */
            g_aui32_len[i32_id] = g_aui32_len[i32_link];
            g_aui32_rate[i32_id] = g_aui32_rate[i32_link];
            S_sfx[i32_id].data = S_sfx[i32_link].data;
        }
    }
/* no handle yet */
    for (i32_id = 0; i32_id < CHANNELS; i32_id++)
    {
/* no handle in any channel */
        g_as_chan[i32_id].i32_handle = NONE;
    }
/* the music's chip, then the tick */
    music_init();
    g_ui32_running = ONE;
    IO_REG(R_TICK) = TICK_ON | TICK_CLEAR;
/* the tick drives the mixing and the music */
    ints_start();
}

/* the sound updates itself in the tick */
void I_UpdateSound(void)
{
}

/* the sound updates itself in the tick */
void I_SubmitSound(void)
{
}

/* the end: the tick stops */
void I_ShutdownSound(void)
{
    IO_REG(R_TICK) = TICK_CLEAR;
    g_ui32_running = 0;
}

/* the channels: always CHANNELS, whatever the settings say */
void I_SetChannels(void)
{
    numChannels = CHANNELS;
}

/* the volume of the effects (Doom keeps it in snd_SfxVolume) */
void I_SetSfxVolume(int i32_volume)
{
    snd_SfxVolume = i32_volume;
}

/* the effect's lump (-1 when the WAD has none) */
int I_GetSfxLumpNum(sfxinfo_t *ps_sfx)
{
/* local variables */
    char ac_name[LUMP_NAME_LEN];
    int32_t i32_lump;

/* start values */
    snprintf(ac_name, sizeof(ac_name), "ds%s", ps_sfx->name);
    i32_lump = W_CheckNumForName(ac_name);
    return (int)i32_lump;
}

/* the step of an effect at a pitch */
static uint32_t step_of(int32_t i32_id, int32_t i32_pitch)
{
/* local variables */
    uint64_t ui64_step;

/* start values: the effect's rate against the output's, times the pitch */
    if ((i32_pitch < 0) || (i32_pitch >= PITCHES))
    {
        i32_pitch = PITCH_NORM;
    }
    ui64_step = ((uint64_t)g_aui32_rate[i32_id] * g_aui32_pitch[i32_pitch]) / (uint64_t)SFX_RATE;
/* 16.16 */
    return (uint32_t)ui64_step;
}

/* Doom's volume (0..15) as the mixer's */
static int32_t mix_volume(int32_t i32_vol)
{
/* local variables */
    int32_t i32_out;

/* start values */
    i32_out = i32_vol * VOL_SCALE;
    if (i32_out > VOL_MAX)
    {
        i32_out = VOL_MAX;
    }
/* not below 0 */
    if (i32_out < 0)
    {
        i32_out = 0;
    }
    return i32_out;
}

/* an effect starts: a free channel, else the one that has played longest; its handle */
int I_StartSound(int i32_id, int i32_vol, int i32_sep, int i32_pitch, int i32_priority)
{
/* local variables */
    int32_t i32_index;
    int32_t i32_use;
    int32_t i32_oldest;
/* the channel, the handle */
    int32_t i32_handle;
    uint32_t ui32_state;

/* start values */
    i32_index = 0;
    i32_use = NONE;
    i32_oldest = 0;
/* none chosen yet */
    i32_handle = NONE;
    ui32_state = 0;
    (void)i32_sep;
/* unused arguments */
    (void)i32_priority;
/* unused arguments */
    if ((i32_id > 0) && (i32_id < NUMSFX) && (g_apui8_sfx[i32_id] != NULL))
    {
        ui32_state = ints_off();
/* a channel that is free, or the oldest */
        for (i32_index = 0; (i32_index < CHANNELS) && (i32_use == NONE); i32_index++)
        {
            if (g_as_chan[i32_index].pui8_data == NULL)
            {
                i32_use = i32_index;
            }
/* else the oldest */
            else if (g_as_chan[i32_index].i32_handle < g_as_chan[i32_oldest].i32_handle)
            {
                i32_oldest = i32_index;
            }
        }
        if (i32_use == NONE)
        {
/* no free one: the oldest */
            i32_use = i32_oldest;
        }
/* the new handle */
        i32_handle = g_i32_next_handle;
        g_i32_next_handle++;
        g_as_chan[i32_use].pui8_data = g_apui8_sfx[i32_id];
/* its samples */
        g_as_chan[i32_use].ui32_end = g_aui32_len[i32_id] << FRAC;
/* the samples from the start */
        g_as_chan[i32_use].ui32_pos = 0;
        g_as_chan[i32_use].ui32_step = step_of(i32_id, i32_pitch);
        g_as_chan[i32_use].i32_vol = mix_volume(i32_vol);
/* from the start */
        g_as_chan[i32_use].i32_handle = i32_handle;
/* the step, volume, handle and effect */
        g_as_chan[i32_use].i32_id = i32_id;
        ints_restore(ui32_state);
    }
    return (int)i32_handle;
}

/* the channel of a handle, NONE when it has ended */
static int32_t chan_of(int32_t i32_handle)
{
/* local variables */
    int32_t i32_index;
    int32_t i32_found;

/* start values */
    i32_index = 0;
    i32_found = NONE;
    for (i32_index = 0; i32_index < CHANNELS; i32_index++)
    {
/* the channel that plays this handle */
        if ((g_as_chan[i32_index].pui8_data != NULL) && (g_as_chan[i32_index].i32_handle == i32_handle))
        {
            i32_found = i32_index;
        }
    }
    return i32_found;
}

/* an effect stops */
void I_StopSound(int i32_handle)
{
/* local variables */
    uint32_t ui32_state;
    int32_t i32_chan;

/* start values */
    ui32_state = ints_off();
    i32_chan = chan_of(i32_handle);
    if (i32_chan != NONE)
    {
/* it ends */
        g_as_chan[i32_chan].pui8_data = NULL;
    }
    ints_restore(ui32_state);
}

/* an effect still plays */
int I_SoundIsPlaying(int i32_handle)
{
/* local variables */
    int32_t i32_playing;

/* start values */
    i32_playing = (chan_of(i32_handle) != NONE) ? ONE_I : 0;
    return (int)i32_playing;
}

/* a playing effect's volume and pitch change (the listener moved) */
void I_UpdateSoundParams(int i32_handle, int i32_vol, int i32_sep, int i32_pitch)
{
/* local variables */
    uint32_t ui32_state;
    int32_t i32_chan;

/* start values */
    (void)i32_sep;
    ui32_state = ints_off();
    i32_chan = chan_of(i32_handle);
/* the volume and pitch change */
    if (i32_chan != NONE)
    {
        g_as_chan[i32_chan].i32_vol = mix_volume(i32_vol);
        g_as_chan[i32_chan].ui32_step = step_of(g_as_chan[i32_chan].i32_id, i32_pitch);
    }
/* the interrupt back on */
    ints_restore(ui32_state);
}

/* one output sample: all channels mixed */
static int32_t mix_one(void)
{
/* local variables */
    int32_t i32_sum;
    int32_t i32_index;
    channel_t *ps_chan;

/* start values */
    i32_sum = 0;
    i32_index = 0;
    ps_chan = NULL;
/* no channel yet */
    for (i32_index = 0; i32_index < CHANNELS; i32_index++)
    {
        ps_chan = &g_as_chan[i32_index];
        if (ps_chan->pui8_data != NULL)
        {
/* the next sample of the channel */
            i32_sum += ((int32_t)ps_chan->pui8_data[ps_chan->ui32_pos >> FRAC] - SAMPLE_MID) * ps_chan->i32_vol;
/* the next sample, scaled by the volume */
            ps_chan->ui32_pos += ps_chan->ui32_step;
/* the effect has ended */
            if (ps_chan->ui32_pos >= ps_chan->ui32_end)
            {
                ps_chan->pui8_data = NULL;
            }
        }
    }
    i32_sum >>= MIX_SHIFT;
/* clipped to 16 bits */
    if (i32_sum > SAMPLE_MAX)
    {
        i32_sum = SAMPLE_MAX;
    }
    if (i32_sum < SAMPLE_MIN)
    {
/* clipped below */
        i32_sum = SAMPLE_MIN;
    }
    return i32_sum;
}

/* the 140 Hz tick (interrupt): the music's step, the FIFO filled up */
void sound_tick(void)
{
/* local variables */
    uint32_t ui32_free;

/* start values */
    IO_REG(R_TICK) = TICK_ON | TICK_CLEAR;
    ui32_free = IO_REG(R_SFX) & SFX_FREE_MASK;
    if (g_ui32_running != 0)
    {
/* the music's events, then the samples */
        music_tick();
/* samples until the FIFO holds FIFO_TARGET */
        while ((FIFO_SIZE - ui32_free) < FIFO_TARGET)
        {
            IO_REG(R_SFX) = (uint32_t)mix_one() & SAMPLE_MASK;
            ui32_free--;
        }
    }
}
