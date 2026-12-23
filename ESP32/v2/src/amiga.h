/* amiga.h -- LAmiga (Amiga 1200: the Minimig-AGA core, LAmiga/10cl025): what the MiST's ARM controller does */
/* for the core, done by the ESP32: the Kickstart from the card into the SDRAM, the machine's settings, the */
/* floppy drives (ADF files) */
#ifndef AMIGA_H
#define AMIGA_H

/* the headers this one needs */
#include <stdint.h>
#include <stdbool.h>

/* results */
#define AMIGA_OK 0
/* a transfer of no bytes or too many */
#define AMIGA_EARG (-80)
/* no memory for the buffers */
#define AMIGA_EMEM (-81)
/* the link dropped or delayed a byte (the transfer may be incomplete) */
#define AMIGA_ELINK (-82)
/* no folder AMIGA in the card's root */
#define AMIGA_ENODIR (-83)
/* no Kickstart file in it */
#define AMIGA_ENOKICK (-84)
/* a Kickstart of a size the core cannot take, or an Amiga Forever ROM without its ROM.KEY */
#define AMIGA_EKICK (-85)
/* not a floppy image (901,120 bytes) */
#define AMIGA_EADF (-86)
/* card error */
#define AMIGA_EIO (-87)
/* no hard disk image of that name, or too small */
#define AMIGA_EHDF (-88)

/* the most bytes of one transfer on the core's SPI bus */
#define AMIGA_SPI_MAX 4096u
/* the floppy drives (DF0, DF1) */
#define AMIGA_DRIVES 2
/* the core's SPI chip selects (rtl/am_spi.v): Paula (floppy, hard disk), userio (settings, memory) */
#define AMIGA_SEL_PAULA 1u
#define AMIGA_SEL_USERIO 2u

/* esp_hw.cpp: one transfer of ui32_count bytes to the chip select; the core's answers into pui8_rx */
/* (may be NULL). AMIGA_OK, AMIGA_EARG, AMIGA_EMEM, AMIGA_ELINK */
int32_t amiga_spi(uint32_t ui32_sel, const uint8_t *pui8_tx, uint8_t *pui8_rx, uint32_t ui32_count);
/* esp_hw.cpp: the machine word was changed outside amiga_spi (it is written again before the next transfer) */
void amiga_sel_forget(void);
/* a chip select value that is never written: the machine word is not known */
#define AMIGA_SEL_UNKNOWN 0xFFFFFFFFu
/* esp_hw.cpp: link errors seen by amiga_spi since the start */
uint32_t amiga_spi_errors(void);

/* Find the folder AMIGA in the card's root, load its Kickstart (KICK.ROM, else the first .ROM file; an */
/* Amiga Forever ROM with the ROM.KEY beside it) and start the Amiga: AMIGA_OK or an error above */
int32_t amiga_start(void);
/* main loop: the floppy drives' requests (one sector or one piece of a written track per call) */
void amiga_service(void);
/* a floppy image into a drive (0 = DF0): AMIGA_OK, AMIGA_EADF, AMIGA_EIO */
int32_t amiga_insert(int32_t i32_drive, uint32_t ui32_clus, uint32_t ui32_size, bool b_ro, const char *pc_name);
/* the hard disk image (long name in the folder AMIGA) chosen and the Amiga started again with it: */
/* AMIGA_OK, AMIGA_EHDF or amiga_start's errors */
int32_t amiga_hdf(const char *pc_name);
/* a hard disk image is attached */
bool amiga_hdf_in(void);
/* the drive empty */
void amiga_eject(int32_t i32_drive);
/* the name of the image in a drive ("" when empty) */
const char *amiga_disk_name(int32_t i32_drive);
/* the card's folder AMIGA (its cluster; 0 = not found: the root) */
uint32_t amiga_folder(void);
/* the console's "amiga [reset]": the state (core version, drives, link errors, the last mouse frame), or */
/* the Amiga's reset */
void amiga_console(const char *pc_arg);
/* back to the state after a start (esp_hw.cpp, when the machine was left) */
void amiga_reset(void);

#endif
