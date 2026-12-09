/* quake.h -- LQuake (id Software's Quake II on the FPGA's RISC-V CPU with drawing units): the game's files */
/* on the SD card, folder QUAKE2 (in it baseq2/pak0.pak, the settings, the saved games) */
#ifndef QUAKE_H
#define QUAKE_H

/* the headers this one needs */
#include <stdint.h>
#include "fat.h"

/* everything went well */
#define QUAKE_OK 0
/* no folder QUAKE2 on the card */
#define QUAKE_ENODIR (-70)

/* Find the folder QUAKE2 in the card's root and start the game (its program is in the machine's flash). */
/* QUAKE_OK, QUAKE_ENODIR, FAT_EIO */
int32_t quake_start(void);
/* main loop: answers the game's file requests (read at an offset, write a whole file, delete, list) */
void quake_service(void);
/* the console's "quake [trace on|off | mem ADDR LEN | text ADDR LEN WIDTH | fill ADDR LEN V]" (all numbers */
/* hexadecimal but WIDTH): the state, each request on the console, the machine's memory as bytes or as rows of */
/* text, a test fill (V > 0xFF: each byte = its address's low byte) */
void quake_console(const char *pc_arg);
/* back to the state after a start (esp_hw.cpp, when the machine was left) */
void quake_reset(void);
/* the card's folder QUAKE2 (its cluster; Print Screen saves there) */
uint32_t quake_folder(void);
/* Print Screen: the game held before its next frame, the picture shown (320 x 240) and its palette as a */
/* 256-colour BMP in the folder: FAT_OK or an error */
int32_t quake_screenshot(uint32_t ui32_dir, const char ac_name11[FAT_NAME11_LEN]);

#endif
