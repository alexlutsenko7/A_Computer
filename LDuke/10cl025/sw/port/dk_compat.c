/* dk_compat.c -- LDuke: the few things Chocolate Duke3D's kept files take from their old systems */
/* */
/* filelength (the file's size: DOS's io.h; Chocolate Duke3D makes it only for macOS and Linux), min / max as */
/* functions (Apogee's al_midi.c expected Watcom's), the Sound Blaster's settings (al_midi.c asks for them */
/* only for a Sound Blaster card; LDuke's card is the AdLib: never called), lastPalette (display.c's copy */
/* of the palette, which engine.c reads). */
#include <stdint.h>
#include <sys/stat.h>
/* Apogee's Sound Blaster names */
#include "blaster.h"

/* the palette as the engine set it last (display.c had it) */
uint8_t lastPalette[768];

/* a file's size */
int32_t filelength(int32_t i32_fd)
{
/* local variables */
    struct stat s_stat;
    int32_t i32_size;

/* start values */
    i32_size = 0;
    if (fstat((int)i32_fd, &s_stat) == 0)
    {
        i32_size = (int32_t)s_stat.st_size;
    }
    return i32_size;
}

/* the smaller of two */
int min(int i_a, int i_b)
{
    return (i_a < i_b) ? i_a : i_b;
}

/* the larger of two */
int max(int i_a, int i_b)
{
    return (i_a > i_b) ? i_a : i_b;
}

/* no Sound Blaster */
int BLASTER_GetCardSettings(BLASTER_CONFIG *ps_config)
{
    (void)ps_config;
    return BLASTER_Error;
}

/* (no BLASTER variable) */
int BLASTER_GetEnv(BLASTER_CONFIG *ps_config)
{
    (void)ps_config;
    return BLASTER_Error;
}
