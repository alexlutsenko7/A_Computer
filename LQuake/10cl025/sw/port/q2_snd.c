/* q2_snd.c -- LQuake: Quake II's sound output (snddma: SNDDMA_*) on the machine's sound FIFO */
/* */
/* Quake II mixes into a ring buffer ("DMA buffer": 11025 Hz, mono, 16 bits, RING samples) up to */
/* paintedtime. The 140 Hz tick interrupt (lq_trap.c -> sound_tick) moves the mixed samples into the */
/* FIFO (512 samples, 46 ms) as far as it has room and the game has mixed, so the sound does not depend */
/* on the frame rate. The position the game asks for (SNDDMA_GetDMAPos) is where the FIFO's output is: */
/* the samples moved minus the ones still in the FIFO. */
#include <stdint.h>
#include <string.h>
#include "client/client.h"
#include "client/snd_loc.h"
#include "lquake.h"

/* the ring: samples (a power of two), the rate, the sample's bits, channels */
#define RING 16384
#define RING_MASK (RING - 1)
#define RATE 11025
#define SAMPLE_BITS 16
#define CHANNELS 1
/* the game mixes in pieces of this many samples */
#define CHUNK 1
/* the FIFO's size (R_SFX: its free places) */
#define FIFO_SIZE 512u
#define SAMPLE_MASK 0xFFFFu

/* the ring, the samples moved into the FIFO so far, the sound is on */
static int16_t g_ai16_ring[RING];
static volatile uint32_t g_ui32_pushed = 0;
static volatile uint32_t g_ui32_on = 0;
/* the interrupt control (start.S) */
extern void ints_start(void);
extern uint32_t ints_off(void);
extern void ints_restore(uint32_t ui32_state);

/* the 140 Hz tick (interrupt): the FIFO filled up from the ring, as far as the game has mixed */
void sound_tick(void)
{
/* local variables */
    uint32_t ui32_free;

/* start values */
    IO_REG(R_TICK) = TICK_ON | TICK_CLEAR;
    ui32_free = (g_ui32_on != 0u) ? (IO_REG(R_SFX) & SFX_FREE_MASK) : 0u;
    while ((ui32_free > 0u) && ((int32_t)(g_ui32_pushed - (uint32_t)paintedtime) < 0))
    {
        IO_REG(R_SFX) = (uint32_t)(uint16_t)g_ai16_ring[g_ui32_pushed & RING_MASK] & SAMPLE_MASK;
        g_ui32_pushed++;
        ui32_free--;
    }
}

/* the sound set up: the ring described for the game, the tick on */
qboolean SNDDMA_Init(void)
{
    memset(g_ai16_ring, 0, sizeof(g_ai16_ring));
    memset((void *)&dma, 0, sizeof(dma));
/* the game's view of the ring */
    dma.channels = CHANNELS;
    dma.samples = RING;
    dma.submission_chunk = CHUNK;
    dma.samplebits = SAMPLE_BITS;
    dma.speed = RATE;
    dma.buffer = (byte *)g_ai16_ring;
    g_ui32_pushed = 0;
    g_ui32_on = 1u;
/* the tick drives the output */
    IO_REG(R_TICK) = TICK_ON | TICK_CLEAR;
    ints_start();
    return true;
}

/* where the FIFO's output is in the ring */
int SNDDMA_GetDMAPos(void)
{
/* local variables */
    uint32_t ui32_state;
    uint32_t ui32_in_fifo;
    uint32_t ui32_pos;

/* start values: read with the tick held off */
    ui32_state = ints_off();
    ui32_in_fifo = FIFO_SIZE - (IO_REG(R_SFX) & SFX_FREE_MASK);
    ui32_pos = (g_ui32_pushed - ui32_in_fifo) & RING_MASK;
    ints_restore(ui32_state);
    dma.samplepos = (int)ui32_pos;
    return (int)ui32_pos;
}

/* the game mixes straight into the ring */
void SNDDMA_BeginPainting(void)
{
}

/* the tick takes what was mixed */
void SNDDMA_Submit(void)
{
}

/* the end: the tick stops */
void SNDDMA_Shutdown(void)
{
    g_ui32_on = 0u;
    IO_REG(R_TICK) = TICK_CLEAR;
}
