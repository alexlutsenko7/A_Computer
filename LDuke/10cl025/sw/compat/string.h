/* string.h -- LDuke: newlib's string.h for Chocolate Duke3D. Its global.c has its own strlwr / strupr (on */
/* uint8_t), which newlib also declares (on char): newlib's are hidden here. */
#define strlwr lduke_newlib_strlwr
#define strupr lduke_newlib_strupr
#include_next <string.h>
#undef strlwr
#undef strupr
