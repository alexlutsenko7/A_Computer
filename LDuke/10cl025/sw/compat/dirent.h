/* dirent.h -- LDuke: folder listing for Chocolate Duke3D (newlib has none); answered by sw/port/dk_files.c */
/* through the ESP32 mailbox (MBOX_OP_LIST: the n-th file of the card's folder DUKE3D) */
#ifndef LDUKE_DIRENT_H
#define LDUKE_DIRENT_H

/* the sized types */
#include <stdint.h>

/* the longest name (8.3 + NUL, with room) */
#define DIRENT_NAME_MAX 64

/* one entry */
struct dirent
{
    char d_name[DIRENT_NAME_MAX];
    /* the name's length (BSD; Chocolate Duke3D's game.c reads it) */
    uint16_t d_namlen;
};

/* an open listing: the next index, the entry handed out */
typedef struct
{
    uint32_t ui32_next;
    struct dirent s_entry;
} DIR;

/* the calls */
DIR *opendir(const char *pc_name);
struct dirent *readdir(DIR *ps_dir);
int closedir(DIR *ps_dir);

#endif
