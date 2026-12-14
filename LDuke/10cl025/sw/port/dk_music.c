/* dk_music.c -- LDuke: the game's music calls (audiolib/music.h) on Apogee's MIDI player and OPL2 driver */
/* */
/* Replaces Chocolate Duke3D's SDL_mixer music and the DOS music.c (which chose among sound cards): here */
/* there is one card, the AdLib (the machine's OPL2, dk_opl.c). The MIDI player (audiolib/midi.c, a copy */
/* in sw/patched with one change) reads the song and calls Apogee's OPL2 driver (audiolib/al_midi.c, */
/* unchanged) with the instruments of the game's D3DTIMBR.TMB; it runs as a task of dk_task.c on the */
/* 140 Hz tick. PlayMusic loads a song (a MIDI file of DUKE3D.GRP) and plays it in a loop. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
/* the engine's files; Apogee's music, MIDI player, OPL2 driver and card names */
#include "lduke.h"
#include "filesystem.h"
#include "music.h"
#include "midi.h"
#include "al_midi.h"
#include "sndcards.h"

/* the volume's range (music.h) */
#define VOLUME_MAX 255
/* a MIDI file's first bytes ("MThd") and their number */
#define MIDI_MAGIC "MThd"
#define MIDI_MAGIC_LEN 4u
/* the engine: a file not found */
#define NO_FILE (-1)
/* yes / no */
#define YES 1
#define NO 0

/* the player's calls into the OPL2 driver */
static midifuncs g_s_funcs;
/* the driver is running */
static int32_t g_i32_ready = NO;
/* the song being played (its bytes stay while it plays) */
static uint8_t *g_pui8_song = NULL;
/* the last error */
int MUSIC_ErrorCode = MUSIC_Ok;
/* the card (midi.c asks): none until MUSIC_Init, then the AdLib */
int MUSIC_SoundDevice = -1;

/* a text for an error code */
char *MUSIC_ErrorString(int i_error)
{
/* local variables */
    char *pc_text;

/* start values */
    pc_text = (i_error == MUSIC_Ok) ? "LDuke music: ok" : "LDuke music: error";
    return pc_text;
}

/* the OPL2 driver started, the player told to call it (whatever card the settings name) */
int MUSIC_Init(int i_card, int i_address)
{
/* local variables */
    int32_t i32_index;
    int i_result;

/* start values */
    i32_index = 0;
    i_result = MUSIC_Ok;
    (void)i_card;
    (void)i_address;
    for (i32_index = 0; i32_index < (int32_t)(sizeof(MIDI_PatchMap) / sizeof(MIDI_PatchMap[0])); i32_index++)
    {
        MIDI_PatchMap[i32_index] = (char)i32_index;
    }
    opl_reset();
    if (AL_Init(Adlib) != AL_Ok)
    {
        MUSIC_ErrorCode = MUSIC_FMNotDetected;
        i_result = MUSIC_Error;
    }
    else
    {
/* the player's calls, as music.c gave them for an FM card */
        memset(&g_s_funcs, 0, sizeof(g_s_funcs));
        g_s_funcs.NoteOff = AL_NoteOff;
        g_s_funcs.NoteOn = AL_NoteOn;
        g_s_funcs.ControlChange = AL_ControlChange;
        g_s_funcs.ProgramChange = AL_ProgramChange;
        g_s_funcs.PitchBend = AL_SetPitchBend;
        MIDI_SetMidiFuncs(&g_s_funcs);
        MUSIC_SoundDevice = Adlib;
        g_i32_ready = YES;
    }
    return i_result;
}

/* the song stops, the driver ends */
int MUSIC_Shutdown(void)
{
    MIDI_StopSong();
    if (g_i32_ready != NO)
    {
        AL_Shutdown();
    }
    g_i32_ready = NO;
    return MUSIC_Ok;
}

/* the highest MIDI channel the FM driver plays */
void MUSIC_SetMaxFMMidiChannel(int i_channel)
{
    AL_SetMaxMidiChannel(i_channel);
}

/* the music's volume, 0 .. 255 */
void MUSIC_SetVolume(int i_volume)
{
    if (i_volume < 0)
    {
        i_volume = 0;
    }
    if (i_volume > VOLUME_MAX)
    {
        i_volume = VOLUME_MAX;
    }
    if (g_i32_ready != NO)
    {
        MIDI_SetVolume(i_volume);
    }
}

/* one MIDI channel's own volume */
void MUSIC_SetMidiChannelVolume(int i_channel, int i_volume)
{
    MIDI_SetUserChannelVolume(i_channel, i_volume);
}

/* the channels' own volumes back to full */
void MUSIC_ResetMidiChannelVolumes(void)
{
    MIDI_ResetUserChannelVolume();
}

/* the music's volume */
int MUSIC_GetVolume(void)
{
/* local variables */
    int i_volume;

/* start values */
    i_volume = (g_i32_ready != NO) ? MIDI_GetVolume() : 0;
    return i_volume;
}

/* loop at the song's end, or stop */
void MUSIC_SetLoopFlag(int i_loop)
{
    MIDI_SetLoopFlag(i_loop);
}

/* a song is playing */
int MUSIC_SongPlaying(void)
{
    return MIDI_SongPlaying();
}

/* go on after a pause */
void MUSIC_Continue(void)
{
    MIDI_ContinueSong();
}

/* pause */
void MUSIC_Pause(void)
{
    MIDI_PauseSong();
}

/* stop the song */
int MUSIC_StopSong(void)
{
    MIDI_StopSong();
    MUSIC_ErrorCode = MUSIC_Ok;
    return MUSIC_Ok;
}

/* play a song (a MIDI file in memory) */
int MUSIC_PlaySong(char *pc_song, int i_loop)
{
/* local variables */
    int i_result;

/* start values */
    i_result = MUSIC_Ok;
    if (g_i32_ready == NO)
    {
        MUSIC_ErrorCode = MUSIC_InvalidCard;
        i_result = MUSIC_Warning;
    }
    else
    {
        MIDI_StopSong();
        if (MIDI_PlaySong((unsigned char *)pc_song, i_loop) != MIDI_Ok)
        {
            MUSIC_ErrorCode = MUSIC_MidiError;
            i_result = MUSIC_Warning;
        }
    }
    return i_result;
}

/* the song's context (loops within the song) */
void MUSIC_SetContext(int i_context)
{
    MIDI_SetContext(i_context);
}

/* (read back) */
int MUSIC_GetContext(void)
{
    return MIDI_GetContext();
}

/* the place in the song: by ticks, by time, by measure */
void MUSIC_SetSongTick(uint32_t ui32_ticks)
{
    MIDI_SetSongTick(ui32_ticks);
}

/* (by milliseconds) */
void MUSIC_SetSongTime(uint32_t ui32_ms)
{
    MIDI_SetSongTime(ui32_ms);
}

/* (by measure, beat and tick) */
void MUSIC_SetSongPosition(int i_measure, int i_beat, int i_tick)
{
    MIDI_SetSongPosition(i_measure, i_beat, i_tick);
}

/* where the song is */
void MUSIC_GetSongPosition(songposition *ps_pos)
{
    MIDI_GetSongPosition(ps_pos);
}

/* how long it is */
void MUSIC_GetSongLength(songposition *ps_pos)
{
    MIDI_GetSongLength(ps_pos);
}

/* no fades on this card: the volume is set at once */
int MUSIC_FadeVolume(int i_volume, int i_ms)
{
    (void)i_ms;
    MUSIC_SetVolume(i_volume);
    return MUSIC_Ok;
}

/* (no fade running) */
int MUSIC_FadeActive(void)
{
    return NO;
}

/* (nothing to stop) */
void MUSIC_StopFade(void)
{
}

/* a MIDI channel's events to a function of the game */
void MUSIC_RerouteMidiChannel(int i_channel, int (*pf_function)(int i_event, int i_c1, int i_c2))
{
    MIDI_RerouteMidiChannel(i_channel, pf_function);
}

/* the game's instruments (D3DTIMBR.TMB) over the driver's own */
void MUSIC_RegisterTimbreBank(unsigned char *pui8_timbres)
{
    AL_RegisterTimbreBank(pui8_timbres);
}

/* a song of the game's files, loaded and played in a loop (sounds.c's playmusic) */
void PlayMusic(char *pc_name)
{
/* local variables */
    int32_t i32_fd;
    int32_t i32_len;
    uint8_t *pui8_new;

/* start values */
    i32_fd = kopen4load(pc_name, 0);
    i32_len = 0;
    pui8_new = NULL;
    if (i32_fd != NO_FILE)
    {
        i32_len = kfilelength(i32_fd);
        pui8_new = (uint8_t *)malloc((size_t)i32_len);
        if (pui8_new != NULL)
        {
            kread(i32_fd, pui8_new, i32_len);
        }
        kclose(i32_fd);
    }
/* a MIDI file: the old song stops and goes, the new one plays */
    if ((pui8_new != NULL) && (i32_len > (int32_t)MIDI_MAGIC_LEN) && (memcmp(pui8_new, MIDI_MAGIC, MIDI_MAGIC_LEN) == 0))
    {
        MUSIC_StopSong();
        free(g_pui8_song);
        g_pui8_song = pui8_new;
        MUSIC_PlaySong((char *)g_pui8_song, MUSIC_LoopSong);
    }
    else
    {
/* not a song: nothing changes */
        free(pui8_new);
    }
}
