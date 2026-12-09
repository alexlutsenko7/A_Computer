/* doom.h -- LDoom (id Software's Doom on the FPGA's RISC-V CPU): the WAD file, the game's files */
/* (settings, saved games) and the screenshot */
#ifndef DOOM_H
#define DOOM_H

/* the headers this one needs */
#include <stdint.h>
#include "fat.h"

/* everything went well */
#define DOOM_OK 0
/* not a WAD file */
#define DOOM_EBAD (-60)
/* larger than the machine takes (20 MB) */
#define DOOM_ESIZE (-61)
/* doom_status: a WAD is loaded */
#define DOOM_WAD_IN 1

/* a function that shows how far the loading is (bytes done, of all) */
typedef void (*doom_progress_fn)(uint32_t ui32_done, uint32_t ui32_total);

/* Load the WAD file (first cluster ui32_clus, name pc_name) of folder ui32_dir into the machine's */
/* SDRAM and start Doom. The CPU is held while the file is written; its settings and saved games */
/* are in the same folder from then on (the game asks for them through the mailbox, doom_service). */
/* DOOM_OK, DOOM_EBAD, DOOM_ESIZE, FAT_EIO */
int32_t doom_load(uint32_t ui32_dir, uint32_t ui32_clus, const char *pc_name, doom_progress_fn pf_progress);
/* main loop: answers the game's file requests (read / write a whole file in the WAD's folder) */
void doom_service(void);
/* the WAD's name into pc_text while one is loaded: DOOM_WAD_IN, else 0 */
int32_t doom_status(char *pc_text);
/* Print Screen: the picture shown (320 x 200, its palette) as a 256-colour BMP; the game waits */
/* meanwhile. DOOM_OK, FAT_* */
int32_t doom_screenshot(uint32_t ui32_dir, const char ac_name11[FAT_NAME11_LEN]);
/* back to the state after a start (esp_hw.cpp, when the machine was left) */
void doom_reset(void);

#endif
