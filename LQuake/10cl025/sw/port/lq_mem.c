/* lq_mem.c -- LQuake: memcpy and memset a word at a time */
/* */
/* The C library (newlib nano) has both as byte loops: one byte per loop step. Quake II copies and clears */
/* megabytes while a level loads (lumps, textures, the hunk), so these take their place: whole 32-bit words */
/* when both addresses allow it, bytes for the rest. The loops must not become calls of themselves: the */
/* compiler's pattern recognition is off for this file's functions. */
#include <stddef.h>
#include <stdint.h>

/* the low address bits of a word, bytes per word */
#define WORD_MASK 3u
#define WORD_BYTES 4u
/* words per unrolled step */
#define STEP_WORDS 4u
/* the word's index in the step */
#define W1 1u
#define W2 2u
#define W3 3u
/* the fill value's byte */
#define BYTE_MASK 0xFFu
/* the fill byte in all four bytes of a word */
#define FILL_REPEAT 0x01010101u

/* bytes copied: words when source and destination are aligned alike */
__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *memcpy(void *p_dst, const void *p_src, size_t ui_len)
{
/* local variables */
    uint8_t *pui8_dst;
    const uint8_t *pui8_src;
    uint32_t *pui32_dst;
    const uint32_t *pui32_src;

/* start values */
    pui8_dst = (uint8_t *)p_dst;
    pui8_src = (const uint8_t *)p_src;
    pui32_dst = NULL;
    pui32_src = NULL;
/* the same offset in a word: bytes up to the word, then words */
    if ((((uintptr_t)pui8_dst ^ (uintptr_t)pui8_src) & WORD_MASK) == 0u)
    {
        while ((ui_len != 0u) && (((uintptr_t)pui8_dst & WORD_MASK) != 0u))
        {
            *pui8_dst++ = *pui8_src++;
            ui_len--;
        }
/* four words a step */
        pui32_dst = (uint32_t *)pui8_dst;
        pui32_src = (const uint32_t *)pui8_src;
        while (ui_len >= (STEP_WORDS * WORD_BYTES))
        {
            pui32_dst[0] = pui32_src[0];
            pui32_dst[W1] = pui32_src[W1];
/* the second half of the step */
            pui32_dst[W2] = pui32_src[W2];
            pui32_dst[W3] = pui32_src[W3];
            pui32_dst += STEP_WORDS;
            pui32_src += STEP_WORDS;
            ui_len -= STEP_WORDS * WORD_BYTES;
        }
/* single words */
        while (ui_len >= WORD_BYTES)
        {
            *pui32_dst++ = *pui32_src++;
            ui_len -= WORD_BYTES;
        }
        pui8_dst = (uint8_t *)pui32_dst;
        pui8_src = (const uint8_t *)pui32_src;
    }
/* the rest (or everything, when the offsets differ) byte by byte */
    while (ui_len != 0u)
    {
        *pui8_dst++ = *pui8_src++;
        ui_len--;
    }
    return p_dst;
}

/* bytes set to one value: words in the middle */
__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *memset(void *p_dst, int i_value, size_t ui_len)
{
/* local variables */
    uint8_t *pui8_dst;
    uint32_t *pui32_dst;
    uint32_t ui32_fill;

/* start values */
    pui8_dst = (uint8_t *)p_dst;
    pui32_dst = NULL;
    ui32_fill = ((uint32_t)i_value & BYTE_MASK) * FILL_REPEAT;
/* bytes up to a word */
    while ((ui_len != 0u) && (((uintptr_t)pui8_dst & WORD_MASK) != 0u))
    {
        *pui8_dst++ = (uint8_t)ui32_fill;
        ui_len--;
    }
/* four words a step */
    pui32_dst = (uint32_t *)pui8_dst;
    while (ui_len >= (STEP_WORDS * WORD_BYTES))
    {
        pui32_dst[0] = ui32_fill;
        pui32_dst[W1] = ui32_fill;
/* the second half of the step */
        pui32_dst[W2] = ui32_fill;
        pui32_dst[W3] = ui32_fill;
        pui32_dst += STEP_WORDS;
        ui_len -= STEP_WORDS * WORD_BYTES;
    }
/* single words, then bytes */
    while (ui_len >= WORD_BYTES)
    {
        *pui32_dst++ = ui32_fill;
        ui_len -= WORD_BYTES;
    }
    pui8_dst = (uint8_t *)pui32_dst;
    while (ui_len != 0u)
    {
        *pui8_dst++ = (uint8_t)ui32_fill;
        ui_len--;
    }
    return p_dst;
}
