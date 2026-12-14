/* duke.h -- LDuke (Duke Nukem 3D on the FPGA's RISC-V CPU): the game's files on the SD card, folder DUKE3D */
/* (in it DUKE3D.GRP, the settings, the saved games) */
#ifndef DUKE_H
#define DUKE_H

/* the headers this one needs */
#include <stdint.h>
#include "fat.h"

/* everything went well */
#define DUKE_OK 0
/* no folder DUKE3D on the card */
#define DUKE_ENODIR (-70)

/* Find the folder DUKE3D in the card's root and start the game (its program is in the machine's flash). */
/* DUKE_OK, DUKE_ENODIR, FAT_EIO */
int32_t duke_start(void);
/* main loop: answers the game's file requests (read at an offset, write a whole file, delete, list) */
void duke_service(void);
/* the console's "duke [trace on|off | mem ADDR LEN | text ADDR LEN WIDTH | fill ADDR LEN V]" (all numbers */
/* hexadecimal but WIDTH): the state, each request on the console, the machine's memory as bytes or as rows of */
/* text, a test fill (V > 0xFF: each byte = its address's low byte) */
void duke_console(const char *pc_arg);
/* back to the state after a start (esp_hw.cpp, when the machine was left) */
void duke_reset(void);
/* the card's folder DUKE3D (its cluster; Print Screen saves there) */
uint32_t duke_folder(void);
/* Print Screen: the game held before its next frame, the picture shown (320 x 200) and its palette as a */
/* 256-colour BMP in the folder: FAT_OK or an error */
int32_t duke_screenshot(uint32_t ui32_dir, const char ac_name11[FAT_NAME11_LEN]);

#endif
