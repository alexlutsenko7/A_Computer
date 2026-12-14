/* stdlib.h -- LDuke: newlib's stdlib.h for Chocolate Duke3D. Its global.c has its own itoa (on uint8_t), */
/* which newlib also declares (on char): newlib's is hidden here. */
#define itoa lduke_newlib_itoa
#include_next <stdlib.h>
#undef itoa
