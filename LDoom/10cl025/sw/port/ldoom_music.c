/* ldoom_music.c -- LDoom: Doom's music (i_sound.h's music part): MUS songs on the OPL2 */
/* */
/* Doom's songs are MUS lumps (a compact MIDI); the PC version played them on the AdLib's OPL2 */
/* with the instruments of the WAD's GENMIDI lump. Here the same: the FPGA has an OPL2 (JTOPL, */
/* rtl/dm_audio.v), this file reads the song one 140 Hz tick at a time (sound_tick) and writes */
/* the chip's registers (R_OPL). Nine voices; a new note takes a free voice, else the oldest. */
/* One voice per instrument (GENMIDI's second voice is not played). Channel 15 is percussion: */
/* the note chooses the instrument (128 + note - 35), which plays its own fixed note. */
/* Written from the MUS and GENMIDI descriptions in the Doom community's documentation and the */
/* YM3812 data sheet; no other player's code. */
#include <stdint.h>
#include <string.h>
/* Doom's headers */
#include "doomdef.h"
#include "w_wad.h"
#include "z_zone.h"
#include "i_sound.h"
/* the port */
#include "ldoom.h"

/* OPL2: voices, the operators' register offsets, registers */
#define VOICES 9
#define OPL_TEST 0x01u
#define OPL_WAVE_ENABLE 0x20u
#define OPL_CSM 0x08u
#define OPL_RHYTHM 0xBDu
#define OPL_TREM 0x20u
#define OPL_LEVEL 0x40u
#define OPL_ATTACK 0x60u
#define OPL_SUSTAIN 0x80u
#define OPL_WAVE 0xE0u
#define OPL_FNUM 0xA0u
#define OPL_KEY 0xB0u
#define OPL_FEEDBACK 0xC0u
/* the carrier's operator is 3 above the modulator's */
#define CARRIER_OFFSET 3u
/* key on; the block's shift; the frequency number's top bits */
#define KEY_ON 0x20u
#define BLOCK_SHIFT 2u
#define FNUM_HI_SHIFT 8u
#define FNUM_LOW 0xFFu
#define FNUM_HI 0x03u
/* the level register: scale (2 bits) and level (6 bits) */
#define LEVEL_MASK 0x3Fu
#define SCALE_MASK 0xC0u
#define LEVEL_MAX 63
/* feedback bit 0: both operators sound (additive) */
#define CONN_ADD 0x01u
/* GENMIDI: header, instruments, an instrument's size, its fields; a voice's fields */
#define GM_HEADER 8u
#define GM_INSTRUMENTS 175
#define GM_SIZE 36u
#define GM_FLAGS 0u
#define GM_FIXED_NOTE 3u
#define GM_VOICE 4u
#define GV_MOD 0u
#define GV_FEEDBACK 6u
#define GV_CAR 7u
#define GV_OFFSET 14u
#define GM_FIXED 0x0001u
/* an operator's five bytes (20, 60, 80, E0, 40) in GENMIDI's order: trem, attack, sustain, wave, scale, level */
#define OP_TREM 0u
#define OP_ATTACK 1u
#define OP_SUSTAIN 2u
#define OP_WAVE 3u
#define OP_SCALE 4u
#define OP_LEVEL 5u
/* MUS: the magic, header fields, event types, controllers */
#define MUS_MAGIC 0x1A53554Du
#define MUS_LEN 4u
#define MUS_START 6u
#define EV_RELEASE 0u
#define EV_PLAY 1u
#define EV_BEND 2u
#define EV_SYSTEM 3u
#define EV_CONTROL 4u
#define EV_MEASURE 5u
#define EV_END 6u
#define EV_LAST 0x80u
#define EV_TYPE_SHIFT 4u
#define EV_TYPE_MASK 0x7u
#define EV_CHAN_MASK 0xFu
#define DATA_MASK 0x7Fu
#define DATA_MORE 0x80u
#define DELAY_SHIFT 7u
#define CTL_INSTRUMENT 0u
#define CTL_VOLUME 3u
#define SYS_SOUNDS_OFF 10u
#define SYS_NOTES_OFF 11u
/* channels; the percussion channel and its notes */
#define CHANNELS 16
#define PERC_CHAN 15
#define PERC_FIRST 35
#define PERC_LAST 81
#define PERC_BASE 128
/* notes: per octave, the highest; volumes; the bend's middle and steps per semitone */
#define NOTES 12
#define NOTE_MAX 127
#define VOL_MAX 127
#define VOL_DEFAULT 100
#define MUSVOL_MAX 15
#define BEND_MID 128
#define BEND_STEP 64
#define BEND_FRAC 64
/* the highest block; the largest frequency number */
#define BLOCK_MAX 7
#define FNUM_MAX 0x3FFu
/* the OPL FIFO is full */
#define OPL_FULL OPL_BUSY
/* yes / no / none */
#define YES 1u
#define NO 0u
#define NONE (-1)
/* one (unsigned) */
#define ONE 1u
/* one */
#define ONE_I 1

/* the frequency numbers of C4 .. B4 in block 4 (and C5 for the bend) */
static const uint32_t g_aui32_fnum[NOTES + ONE_I] = { 345, 365, 387, 410, 435, 460, 488, 517, 547, 580, 615, 651, 690 };
/* attenuation (0.75 dB steps) of a volume 0..127: 20 log10(127 / v) / 0.75 */
static const uint8_t g_aui8_atten[VOL_MAX + ONE_I] =
{
    63, 56, 48, 43, 40, 37, 35, 34, 32, 31, 29, 28, 27, 26, 26, 25, 24, 23, 23, 22, 21, 21, 20, 20, 19, 19, 18, 18,
    18, 17, 17, 16, 16, 16, 15, 15, 15, 14, 14, 14, 13, 13, 13, 13, 12, 12, 12, 12, 11, 11, 11, 11, 10, 10, 10, 10,
    9, 9, 9, 9, 9, 8, 8, 8, 8, 8, 8, 7, 7, 7, 7, 7, 7, 6, 6, 6, 6, 6, 6, 5, 5, 5, 5, 5, 5, 5, 5, 4, 4, 4, 4, 4, 4, 4,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, ONE_I, ONE_I, ONE_I, ONE_I, ONE_I, ONE_I, ONE_I, ONE_I, ONE_I, ONE_I, 0, 0, 0, 0, 0, 0
};
/* the modulators' operator offsets of the nine voices */
static const uint8_t g_aui8_op[VOICES] = { 0x00, 0x01, 0x02, 0x08, 0x09, 0x0A, 0x10, 0x11, 0x12 };

/* a voice: its channel, note, instrument (NONE: free), velocity, keyed, age */
typedef struct
{
    int32_t i32_chan;
    int32_t i32_note;
    int32_t i32_inst;
/* the note's velocity */
    int32_t i32_vel;
    uint32_t ui32_on;
    uint32_t ui32_age;
/* keyed, its age (for stealing the oldest) */
} voice_t;

/* the voices; the channels' instrument, volume, bend, last note volume */
static voice_t g_as_voice[VOICES];
static int32_t g_ai32_inst[CHANNELS];
static int32_t g_ai32_vol[CHANNELS];
/* the pitch bends */
static int32_t g_ai32_bend[CHANNELS];
static int32_t g_ai32_last_vel[CHANNELS];
/* GENMIDI; the song: data, length, where, the start, playing, looping, paused, the delay */
static const uint8_t *g_pui8_genmidi = NULL;
static const uint8_t *g_pui8_song = NULL;
static uint32_t g_ui32_song_len = 0;
/* where the song is */
static uint32_t g_ui32_pos = 0;
static uint32_t g_ui32_start = 0;
static uint32_t g_ui32_playing = NO;
/* looping */
static uint32_t g_ui32_loop = NO;
static uint32_t g_ui32_paused = NO;
static uint32_t g_ui32_delay = 0;
/* the music volume 0..15, the age counter */
static int32_t g_i32_musvol = MUSVOL_MAX;
static uint32_t g_ui32_age = 0;

/* one OPL2 register written (waits while the FIFO is full) */
static void opl(uint32_t ui32_reg, uint32_t ui32_value)
{
    while ((IO_REG(R_OPL) & OPL_FULL) != 0)
    {
    }
    IO_REG(R_OPL) = ui32_reg & FNUM_LOW;
/* then the data */
    while ((IO_REG(R_OPL) & OPL_FULL) != 0)
    {
    }
    IO_REG(R_OPL) = OPL_ADDR | (ui32_value & FNUM_LOW);
}

/* a 16-bit value of the song */
static uint32_t song16(uint32_t ui32_at)
{
/* local variables */
    uint32_t ui32_value;
    uint16_t ui16_value;

/* start values: two bytes, little endian (the CPU's order) */
    memcpy(&ui16_value, &g_pui8_song[ui32_at], sizeof(ui16_value));
    ui32_value = ui16_value;
    return ui32_value;
}

/* an instrument's record in GENMIDI */
static const uint8_t *instrument(int32_t i32_inst)
{
/* local variables */
    const uint8_t *pui8_rec;

/* start values */
    pui8_rec = g_pui8_genmidi + GM_HEADER + ((uint32_t)i32_inst * GM_SIZE);
    return pui8_rec;
}

/* a voice's key off (the note fades with the instrument's release) */
static void key_off(int32_t i32_voice)
{
    opl(OPL_KEY + (uint32_t)i32_voice, 0);
    g_as_voice[i32_voice].ui32_on = NO;
}

/* the level of an operator: the instrument's own plus the volume's attenuation */
static uint32_t level(uint32_t ui32_reg_value, int32_t i32_atten)
{
/* local variables */
    int32_t i32_level;
    uint32_t ui32_out;

/* start values */
    i32_level = (int32_t)(ui32_reg_value & LEVEL_MASK) + i32_atten;
    if (i32_level > LEVEL_MAX)
    {
        i32_level = LEVEL_MAX;
    }
/* the scale bits kept */
    ui32_out = (ui32_reg_value & SCALE_MASK) | (uint32_t)i32_level;
    return ui32_out;
}

/* the attenuation of a voice: its velocity, its channel's volume, the music volume */
static int32_t voice_atten(int32_t i32_voice)
{
/* local variables */
    int32_t i32_vol;
    int32_t i32_atten;

/* start values */
    i32_vol = (g_as_voice[i32_voice].i32_vel * g_ai32_vol[g_as_voice[i32_voice].i32_chan]) / VOL_MAX;
    i32_vol = (i32_vol * g_i32_musvol) / MUSVOL_MAX;
    i32_atten = g_aui8_atten[i32_vol];
/* the attenuation */
    return i32_atten;
}

/* a voice's levels written (the carrier always, the modulator too when both sound) */
static void voice_levels(int32_t i32_voice)
{
/* local variables */
    const uint8_t *pui8_v;
    uint32_t ui32_op;
    int32_t i32_atten;

/* start values */
    pui8_v = instrument(g_as_voice[i32_voice].i32_inst) + GM_VOICE;
    ui32_op = g_aui8_op[i32_voice];
    i32_atten = voice_atten(i32_voice);
/* the carrier's level always */
    opl(OPL_LEVEL + ui32_op + CARRIER_OFFSET, level((uint32_t)pui8_v[GV_CAR + OP_SCALE] | pui8_v[GV_CAR + OP_LEVEL], i32_atten));
    if ((pui8_v[GV_FEEDBACK] & CONN_ADD) != 0)
    {
        opl(OPL_LEVEL + ui32_op, level((uint32_t)pui8_v[GV_MOD + OP_SCALE] | pui8_v[GV_MOD + OP_LEVEL], i32_atten));
    }
/* the modulator only shapes the sound: its own level */
    else
    {
        opl(OPL_LEVEL + ui32_op, (uint32_t)pui8_v[GV_MOD + OP_SCALE] | pui8_v[GV_MOD + OP_LEVEL]);
    }
}

/* an instrument's operators into a voice */
static void voice_program(int32_t i32_voice)
{
/* local variables */
    const uint8_t *pui8_v;
    uint32_t ui32_op;

/* start values */
    pui8_v = instrument(g_as_voice[i32_voice].i32_inst) + GM_VOICE;
    ui32_op = g_aui8_op[i32_voice];
/* modulator, carrier, connection */
    opl(OPL_TREM + ui32_op, pui8_v[GV_MOD + OP_TREM]);
    opl(OPL_ATTACK + ui32_op, pui8_v[GV_MOD + OP_ATTACK]);
    opl(OPL_SUSTAIN + ui32_op, pui8_v[GV_MOD + OP_SUSTAIN]);
/* the modulator's wave */
    opl(OPL_WAVE + ui32_op, pui8_v[GV_MOD + OP_WAVE]);
    opl(OPL_TREM + ui32_op + CARRIER_OFFSET, pui8_v[GV_CAR + OP_TREM]);
    opl(OPL_ATTACK + ui32_op + CARRIER_OFFSET, pui8_v[GV_CAR + OP_ATTACK]);
/* the carrier's sustain and release */
    opl(OPL_SUSTAIN + ui32_op + CARRIER_OFFSET, pui8_v[GV_CAR + OP_SUSTAIN]);
    opl(OPL_WAVE + ui32_op + CARRIER_OFFSET, pui8_v[GV_CAR + OP_WAVE]);
    opl(OPL_FEEDBACK + (uint32_t)i32_voice, pui8_v[GV_FEEDBACK]);
}

/* a voice's pitch: note (with the instrument's offset) and the channel's bend; key on or not */
static void voice_pitch(int32_t i32_voice, uint32_t ui32_key)
{
/* local variables */
    const uint8_t *pui8_rec;
    int32_t i32_note;
    int32_t i32_bend;
/* the semitone and block */
    int32_t i32_semi;
    int32_t i32_block;
    uint32_t ui32_fnum;
/* the instrument's flags and its note offset */
    uint16_t ui16_flags;
    int16_t i16_offset;

/* start values */
    pui8_rec = instrument(g_as_voice[i32_voice].i32_inst);
    i32_note = g_as_voice[i32_voice].i32_note;
    i32_bend = g_ai32_bend[g_as_voice[i32_voice].i32_chan] - BEND_MID;
/* a fixed note (percussion), the instrument's offset */
    memcpy(&ui16_flags, pui8_rec + GM_FLAGS, sizeof(ui16_flags));
    memcpy(&i16_offset, pui8_rec + GM_VOICE + GV_OFFSET, sizeof(i16_offset));
    if ((ui16_flags & GM_FIXED) != 0)
    {
/* percussion plays a fixed note */
        i32_note = pui8_rec[GM_FIXED_NOTE];
    }
    i32_note += i16_offset;
/* the bend: whole semitones, then the rest between two frequency numbers */
    i32_note += i32_bend / BEND_STEP;
    i32_bend %= BEND_STEP;
    if (i32_bend < 0)
    {
/* the bend's rest is positive */
        i32_bend += BEND_STEP;
        i32_note--;
    }
    if (i32_note < 0)
    {
/* within the notes there are */
        i32_note = 0;
    }
    if (i32_note > NOTE_MAX)
    {
        i32_note = NOTE_MAX;
    }
/* the semitone within the octave, the octave as block */
    i32_semi = i32_note % NOTES;
    i32_block = (i32_note / NOTES) - ONE_I;
    ui32_fnum = g_aui32_fnum[i32_semi] + (((g_aui32_fnum[i32_semi + ONE_I] - g_aui32_fnum[i32_semi]) * (uint32_t)i32_bend) / BEND_FRAC);
/* below block 0 / above block 7: the frequency number halves / doubles */
    while (i32_block < 0)
    {
        ui32_fnum >>= ONE_I;
        i32_block++;
    }
/* the frequency number doubles, the block halves */
    while ((i32_block > BLOCK_MAX) && (ui32_fnum <= (FNUM_MAX >> ONE_I)))
    {
        ui32_fnum <<= ONE_I;
        i32_block--;
    }
/* the highest block */
    if (i32_block > BLOCK_MAX)
    {
        i32_block = BLOCK_MAX;
    }
    opl(OPL_FNUM + (uint32_t)i32_voice, ui32_fnum & FNUM_LOW);
/* key on (or off) with the block and the frequency number's top bits */
    opl(OPL_KEY + (uint32_t)i32_voice, ((ui32_key == YES) ? KEY_ON : 0) | ((uint32_t)i32_block << BLOCK_SHIFT) |
                                       ((ui32_fnum >> FNUM_HI_SHIFT) & FNUM_HI));
}

/* a note starts */
static void note_on(int32_t i32_chan, int32_t i32_note, int32_t i32_vel)
{
/* local variables */
    int32_t i32_inst;
    int32_t i32_voice;
    int32_t i32_index;

/* start values: the channel's instrument, or the percussion note's */
    i32_inst = g_ai32_inst[i32_chan];
    i32_voice = NONE;
    i32_index = 0;
/* percussion: the note chooses the instrument */
    if (i32_chan == PERC_CHAN)
    {
        i32_inst = ((i32_note >= PERC_FIRST) && (i32_note <= PERC_LAST)) ? (PERC_BASE + i32_note - PERC_FIRST) : NONE;
    }
    if (i32_inst != NONE)
    {
/* a voice not keyed (the one released longest ago), else the oldest */
        for (i32_index = 0; i32_index < VOICES; i32_index++)
        {
            if ((g_as_voice[i32_index].ui32_on == NO) &&
                ((i32_voice == NONE) || (g_as_voice[i32_index].ui32_age < g_as_voice[i32_voice].ui32_age)))
            {
/* a free voice */
                i32_voice = i32_index;
            }
        }
        if (i32_voice == NONE)
        {
            i32_voice = 0;
/* none free: the oldest */
            for (i32_index = ONE_I; i32_index < VOICES; i32_index++)
            {
                if (g_as_voice[i32_index].ui32_age < g_as_voice[i32_voice].ui32_age)
                {
                    i32_voice = i32_index;
                }
            }
/* the oldest stops */
            key_off(i32_voice);
        }
/* the instrument only when it changes, then levels and pitch with key on */
        g_as_voice[i32_voice].i32_chan = i32_chan;
        g_as_voice[i32_voice].i32_note = i32_note;
        g_as_voice[i32_voice].i32_vel = i32_vel;
/* a new instrument: its operators */
        if (g_as_voice[i32_voice].i32_inst != i32_inst)
        {
            g_as_voice[i32_voice].i32_inst = i32_inst;
            voice_program(i32_voice);
        }
/* the levels for this note */
        voice_levels(i32_voice);
        g_ui32_age++;
        g_as_voice[i32_voice].ui32_age = g_ui32_age;
/* keyed */
        g_as_voice[i32_voice].ui32_on = YES;
        voice_pitch(i32_voice, YES);
    }
}

/* a note ends */
static void note_off(int32_t i32_chan, int32_t i32_note)
{
/* local variables */
    int32_t i32_index;

/* start values */
    i32_index = 0;
    for (i32_index = 0; i32_index < VOICES; i32_index++)
    {
        if ((g_as_voice[i32_index].ui32_on == YES) && (g_as_voice[i32_index].i32_chan == i32_chan) &&
/* the voice playing that note */
            (g_as_voice[i32_index].i32_note == i32_note))
        {
            key_off(i32_index);
        }
    }
}

/* every voice keyed off */
static void all_off(void)
{
/* local variables */
    int32_t i32_index;

/* start values */
    i32_index = 0;
    for (i32_index = 0; i32_index < VOICES; i32_index++)
    {
        key_off(i32_index);
    }
}

/* the channels at their start values */
static void channels_reset(void)
{
/* local variables */
    int32_t i32_index;

/* start values */
    i32_index = 0;
    for (i32_index = 0; i32_index < CHANNELS; i32_index++)
    {
        g_ai32_inst[i32_index] = 0;
/* a channel's full volume */
        g_ai32_vol[i32_index] = VOL_DEFAULT;
        g_ai32_bend[i32_index] = BEND_MID;
        g_ai32_last_vel[i32_index] = VOL_DEFAULT;
    }
}

/* the song's next byte (0 past its end) */
static uint32_t next_byte(void)
{
/* local variables */
    uint32_t ui32_byte;

/* start values */
    ui32_byte = 0;
    if (g_ui32_pos < g_ui32_song_len)
    {
        ui32_byte = g_pui8_song[g_ui32_pos];
/* the next byte */
        g_ui32_pos++;
    }
    return ui32_byte;
}

/* one event; YES when the song ended */
static uint32_t event(void)
{
/* local variables */
    uint32_t ui32_head;
    uint32_t ui32_type;
    int32_t i32_chan;
/* the event's two data bytes */
    uint32_t ui32_a;
    uint32_t ui32_b;
    uint32_t ui32_end;

/* start values */
    ui32_head = next_byte();
    ui32_type = (ui32_head >> EV_TYPE_SHIFT) & EV_TYPE_MASK;
    i32_chan = (int32_t)(ui32_head & EV_CHAN_MASK);
/* no data yet */
    ui32_a = 0;
    ui32_b = 0;
    ui32_end = NO;
/* by the event's type */
    switch (ui32_type)
    {
        case EV_RELEASE:
            note_off(i32_chan, (int32_t)(next_byte() & DATA_MASK));
/* a note starts */
            break;
        case EV_PLAY:
            ui32_a = next_byte();
/* a new velocity for the channel */
            if ((ui32_a & DATA_MORE) != 0)
            {
                g_ai32_last_vel[i32_chan] = (int32_t)(next_byte() & DATA_MASK);
            }
            note_on(i32_chan, (int32_t)(ui32_a & DATA_MASK), g_ai32_last_vel[i32_chan]);
/* the pitch bend */
            break;
        case EV_BEND:
            g_ai32_bend[i32_chan] = (int32_t)next_byte();
/* a system event */
            break;
        case EV_SYSTEM:
            ui32_a = next_byte();
/* all sounds off, all notes off */
            if ((ui32_a == SYS_SOUNDS_OFF) || (ui32_a == SYS_NOTES_OFF))
            {
                all_off();
            }
            break;
/* a controller */
        case EV_CONTROL:
            ui32_a = next_byte();
            ui32_b = next_byte() & DATA_MASK;
/* a program change */
            if (ui32_a == CTL_INSTRUMENT)
            {
                g_ai32_inst[i32_chan] = (int32_t)ui32_b;
            }
            else if (ui32_a == CTL_VOLUME)
            {
/* the channel's volume */
                g_ai32_vol[i32_chan] = (int32_t)ui32_b;
            }
            break;
        case EV_MEASURE:
/* the end of a measure */
            break;
        default:
            ui32_end = YES;
/* the end of the score */
            break;
    }
/* the delay after it */
    if ((ui32_end == NO) && ((ui32_head & EV_LAST) != 0))
    {
        do
        {
            ui32_a = next_byte();
            g_ui32_delay = (g_ui32_delay << DELAY_SHIFT) | (ui32_a & DATA_MASK);
        } while (((ui32_a & DATA_MORE) != 0) && (g_ui32_pos < g_ui32_song_len));
    }
/* the song has ended */
    if (g_ui32_pos >= g_ui32_song_len)
    {
        ui32_end = YES;
    }
    return ui32_end;
}

/* one 140 Hz step (from the tick interrupt) */
void music_tick(void)
{
/* local variables */
    uint32_t ui32_end;

/* start values */
    ui32_end = NO;
    if ((g_ui32_playing == YES) && (g_ui32_paused == NO))
    {
        if (g_ui32_delay > 0)
        {
/* one step less */
            g_ui32_delay--;
        }
/* the events up to the next delay */
        while ((g_ui32_delay == 0) && (g_ui32_playing == YES))
        {
            ui32_end = event();
            if ((ui32_end == YES) && (g_ui32_loop == YES))
            {
/* from the start again */
                all_off();
                g_ui32_pos = g_ui32_start;
                g_ui32_delay = 0;
            }
/* played once: it stops */
            else if (ui32_end == YES)
            {
                all_off();
                g_ui32_playing = NO;
            }
        }
    }
}

/* the OPL2 set up (waveforms on, no rhythm mode), every voice silent */
void music_init(void)
{
/* local variables */
    int32_t i32_lump;
    int32_t i32_index;

/* start values */
    i32_lump = W_CheckNumForName("GENMIDI");
    i32_index = 0;
    opl(OPL_TEST, OPL_WAVE_ENABLE);
/* no CSM, no rhythm mode */
    opl(OPL_CSM, 0);
    opl(OPL_RHYTHM, 0);
    for (i32_index = 0; i32_index < VOICES; i32_index++)
    {
/* no instrument in the voice yet */
        g_as_voice[i32_index].i32_inst = NONE;
        g_as_voice[i32_index].ui32_on = NO;
        g_as_voice[i32_index].i32_chan = 0;
/* its age */
        g_as_voice[i32_index].ui32_age = 0;
        opl(OPL_LEVEL + g_aui8_op[i32_index], LEVEL_MAX);
        opl(OPL_LEVEL + g_aui8_op[i32_index] + CARRIER_OFFSET, LEVEL_MAX);
/* silent */
        key_off(i32_index);
    }
    channels_reset();
/* without GENMIDI no music */
    if ((i32_lump >= 0) && (W_LumpLength(i32_lump) >= (int)(GM_HEADER + (GM_INSTRUMENTS * GM_SIZE))))
    {
        g_pui8_genmidi = (const uint8_t *)W_CacheLumpNum(i32_lump, PU_STATIC);
    }
}

/* Doom's music calls (s_sound.c) */
void I_InitMusic(void)
{
}

/* the end of the music */
void I_ShutdownMusic(void)
{
    I_StopSong(ONE_I);
}

/* the music volume: Doom gives 0..15 (and 127 once, as "the most") */
void I_SetMusicVolume(int i32_volume)
{
/* local variables */
    uint32_t ui32_state;
    int32_t i32_index;

/* start values */
    ui32_state = ints_off();
    i32_index = 0;
    g_i32_musvol = (i32_volume > MUSVOL_MAX) ? MUSVOL_MAX : ((i32_volume < 0) ? 0 : i32_volume);
/* the voices playing now */
    for (i32_index = 0; i32_index < VOICES; i32_index++)
    {
        if (g_as_voice[i32_index].ui32_on == YES)
        {
            voice_levels(i32_index);
        }
    }
/* the interrupt back on */
    ints_restore(ui32_state);
}

/* pause: the voices stop */
void I_PauseSong(int i32_handle)
{
/* local variables */
    uint32_t ui32_state;

/* start values */
    (void)i32_handle;
    ui32_state = ints_off();
    g_ui32_paused = YES;
/* the voices stop */
    all_off();
    ints_restore(ui32_state);
}

/* go on */
void I_ResumeSong(int i32_handle)
{
    (void)i32_handle;
    g_ui32_paused = NO;
}

/* a MUS lump: its handle (1), 0 when it is no MUS or there is no GENMIDI */
int I_RegisterSong(void *p_data)
{
/* local variables */
    const uint8_t *pui8_mus;
    uint32_t ui32_magic;
    uint32_t ui32_state;
/* the handle */
    int32_t i32_handle;

/* start values */
    pui8_mus = (const uint8_t *)p_data;
    memcpy(&ui32_magic, pui8_mus, sizeof(ui32_magic));
    i32_handle = 0;
/* a MUS lump and the instruments are there */
    if ((ui32_magic == MUS_MAGIC) && (g_pui8_genmidi != NULL))
    {
        ui32_state = ints_off();
        g_ui32_playing = NO;
/* the song and where its score starts and ends */
        g_pui8_song = pui8_mus;
        g_ui32_start = song16(MUS_START);
        g_ui32_song_len = g_ui32_start + song16(MUS_LEN);
/* the interrupt back on */
        ints_restore(ui32_state);
        i32_handle = ONE_I;
    }
    return (int)i32_handle;
}

/* the song starts from its beginning */
void I_PlaySong(int i32_handle, int i32_looping)
{
/* local variables */
    uint32_t ui32_state;

/* start values */
    ui32_state = ints_off();
    if ((i32_handle != 0) && (g_pui8_song != NULL))
    {
        all_off();
/* the channels at their start values */
        channels_reset();
        g_ui32_pos = g_ui32_start;
        g_ui32_delay = 0;
/* looped or once */
        g_ui32_loop = (i32_looping != 0) ? YES : NO;
        g_ui32_paused = NO;
        g_ui32_playing = YES;
    }
/* the interrupt back on */
    ints_restore(ui32_state);
}

/* the song stops */
void I_StopSong(int i32_handle)
{
/* local variables */
    uint32_t ui32_state;

/* start values */
    (void)i32_handle;
    ui32_state = ints_off();
    g_ui32_playing = NO;
/* the voices stop */
    all_off();
    ints_restore(ui32_state);
}

/* the song's lump is given back */
void I_UnRegisterSong(int i32_handle)
{
/* local variables */
    uint32_t ui32_state;

/* start values */
    (void)i32_handle;
    ui32_state = ints_off();
    g_ui32_playing = NO;
/* no song */
    g_pui8_song = NULL;
    ints_restore(ui32_state);
}
