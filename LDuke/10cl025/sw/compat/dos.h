/* dos.h -- LDuke: the DOS calls of Apogee's music code (audiolib/midi.c): interrupts on and off (one CPU, the */
/* music runs from the game's own loop: nothing to switch) */
#ifndef LDUKE_DOS_H
#define LDUKE_DOS_H

/* interrupts on / off */
void _enable(void);
void _disable(void);

#endif
