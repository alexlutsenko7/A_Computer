/* string.h -- LDoom: newlib's string.h for id's Doom sources. id's w_wad.c has its own strupr */
/* (returning nothing), which newlib also declares (returning char *): newlib's is hidden here. */
#define strupr ldoom_newlib_strupr
#include_next <string.h>
#undef strupr
