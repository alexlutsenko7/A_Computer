/* conio.h -- LDuke: the DOS port calls Apogee's OPL2 driver (audiolib/al_midi.c) makes, here on the machine's OPL2 */
/* */
/* al_midi.c writes the chip with outp(port, register) then outp(port + 1, data), and reads its status at the */
/* port. dk_opl.c turns the two writes into R_OPL writes and answers the status reads. */
#ifndef LDUKE_CONIO_H
#define LDUKE_CONIO_H

/* a byte to a port; a byte from a port */
int outp(unsigned ui_port, int i_value);
int inp(unsigned ui_port);

#endif
