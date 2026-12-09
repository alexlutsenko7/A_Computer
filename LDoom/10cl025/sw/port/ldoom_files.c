/* ldoom_files.c -- LDoom: the files Doom opens */
/* */
/* - the WAD: the ESP32 loaded it into the SDRAM (WAD_BASE, described at WADINFO_BASE). Doom looks */
/* for its game by file name (doom1.wad, doom.wad, doomu.wad, doom2.wad, plutonia.wad, */
/* tnt.wad): the WAD is offered under the name that fits its levels, whatever it is called on */
/* the card. */
/* - every other file (the settings, the saved games) is on the SD card, in the WAD's folder: */
/* the ESP32 reads or writes it whole through the mailbox (ldoom_hw.h MBOX_*). A file opened */
/* for reading comes in its first FIRST_PART bytes, the rest only when Doom reads that far */
/* (the load / save menus read only the first 24 bytes of each of six games). A file opened */
/* for writing collects in memory and goes to the card when it is closed. */
/* - names: Doom's ".doomrc" is LDOOM.CFG; "doomsavN.dsg" gets the game's letters (D1SAVN.DSG, */
/* D2SAVN.DSG, ...) so the games' saves do not mix; others are cut to 8.3. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
/* the port */
#include "ldoom.h"

/* open files at once */
#define MAX_FILES 8
/* the first file descriptor of this table (0-2: the console) */
#define FD_FIRST 3
/* a file's kind: free, the WAD, read from the card, written to the card */
#define K_FREE 0u
#define K_WAD 1u
#define K_READ 2u
#define K_WRITE 3u
/* what a read brings first */
#define FIRST_PART 4096u
/* a write buffer's first size and its growth */
#define WRITE_START 4096u
#define GROW 2u
/* the WAD's header: magic, lump count, directory offset; a directory entry's size, name offset */
#define WAD_HDR_COUNT 4u
#define WAD_HDR_DIR 8u
#define WAD_ENTRY 16u
#define WAD_ENTRY_NAME 8u
#define LUMP_NAME 8u
/* names: an 8.3 name's buffer, the base name's longest part kept */
#define NAME83_LEN 13u
#define BASE_MAX 8u
#define EXT_MAX 3u
/* how long the ESP32 may take for a request (microseconds) */
#define MBOX_TIMEOUT_US 8000000u
/* bytes of a word */
#define WORD_BYTES 4u
/* the saved game's digit in Doom's name "doomsavN.dsg" */
#define SAVE_DIGIT 7u
#define SAVE_PREFIX_LEN 7u
/* demos: how many, the version byte of 1.9 and of this engine */
#define DEMOS 4u
#define DEMO_V19 109u
#define DEMO_V110 110u
/* yes / no */
#define YES 1u
#define NO 0u
/* minus one */
#define MINUS_ONE (-1)
/* one (unsigned) */
#define ONE 1u
/* one */
#define ONE_I 1

/* an open file */
typedef struct
{
    uint32_t ui32_kind;
/* the contents in memory, how much is there, the file's whole length, the read position */
    uint8_t *pui8_data;
    uint32_t ui32_have;
    uint32_t ui32_size;
/* the lump's place in the file */
    uint32_t ui32_pos;
/* a write buffer's size; the file's 8.3 name */
    uint32_t ui32_cap;
    char ac_name[NAME83_LEN];
} file_t;

/* the open files */
static file_t g_as_file[MAX_FILES];
/* the WAD's name for Doom, its letters for the saved games */
static char g_ac_iwad[NAME83_LEN] = "";
static const char *g_pc_save = "DM";

/* where a lump of that name starts in the WAD (NULL: there is none) */
static uint8_t *lump_data(const char *pc_name)
{
/* local variables */
    uint8_t *pui8_wad;
    uint32_t ui32_count;
    uint32_t ui32_dir;
/* the directory's entries */
    uint32_t ui32_index;
    uint32_t ui32_pos;
    char ac_lump[LUMP_NAME + ONE];
/* the result */
    uint8_t *pui8_found;

/* start values */
    pui8_wad = (uint8_t *)WAD_BASE;
    ui32_count = 0;
    ui32_dir = 0;
/* nothing found yet */
    ui32_index = 0;
    ui32_pos = 0;
    pui8_found = NULL;
/* the lump count and the directory's place */
    memcpy(&ui32_count, pui8_wad + WAD_HDR_COUNT, sizeof(ui32_count));
    memcpy(&ui32_dir, pui8_wad + WAD_HDR_DIR, sizeof(ui32_dir));
    ac_lump[LUMP_NAME] = '\0';
/* the directory, entry by entry */
    for (ui32_index = 0; (ui32_index < ui32_count) && (pui8_found == NULL); ui32_index++)
    {
        memcpy(ac_lump, pui8_wad + ui32_dir + (ui32_index * WAD_ENTRY) + WAD_ENTRY_NAME, LUMP_NAME);
        if (strncmp(ac_lump, pc_name, LUMP_NAME) == 0)
        {
/* the lump's offset */
            memcpy(&ui32_pos, pui8_wad + ui32_dir + (ui32_index * WAD_ENTRY), sizeof(ui32_pos));
            pui8_found = pui8_wad + ui32_pos;
        }
    }
    return pui8_found;
}

/* the WAD's demos were recorded by version 1.9; this engine is 1.10 and refuses them, though */
/* the recordings are the same: the version byte of the copy in the SDRAM becomes 110 */
static void demos_as_110(void)
{
/* local variables */
    char ac_name[LUMP_NAME + ONE];
    uint32_t ui32_index;
    uint8_t *pui8_demo;

/* start values */
    ui32_index = 0;
    pui8_demo = NULL;
    for (ui32_index = ONE_I; ui32_index <= DEMOS; ui32_index++)
    {
/* DEMO1 .. DEMO4 */
        snprintf(ac_name, sizeof(ac_name), "DEMO%lu", (unsigned long)ui32_index);
        pui8_demo = lump_data(ac_name);
        if ((pui8_demo != NULL) && (*pui8_demo == DEMO_V19))
        {
/* the same recording, accepted by 1.10 */
            *pui8_demo = DEMO_V110;
        }
    }
}

/* a lump of that name is in the WAD */
static uint32_t has_lump(const char *pc_name)
{
/* local variables */
    const uint8_t *pui8_wad;
    uint32_t ui32_count;
    uint32_t ui32_dir;
/* the directory, the entry being read */
    uint32_t ui32_index;
    char ac_lump[LUMP_NAME + ONE];
    uint32_t ui32_found;

/* start values */
    pui8_wad = (const uint8_t *)WAD_BASE;
    ui32_count = 0;
    ui32_dir = 0;
/* nothing found yet */
    ui32_index = 0;
    ui32_found = NO;
    memcpy(&ui32_count, pui8_wad + WAD_HDR_COUNT, sizeof(ui32_count));
/* the directory's place */
    memcpy(&ui32_dir, pui8_wad + WAD_HDR_DIR, sizeof(ui32_dir));
    ac_lump[LUMP_NAME] = '\0';
/* the directory, entry by entry */
    for (ui32_index = 0; (ui32_index < ui32_count) && (ui32_found == NO); ui32_index++)
    {
        memcpy(ac_lump, pui8_wad + ui32_dir + (ui32_index * WAD_ENTRY) + WAD_ENTRY_NAME, LUMP_NAME);
        if (strncmp(ac_lump, pc_name, LUMP_NAME) == 0)
        {
/* stop at the first match */
            ui32_found = YES;
        }
    }
    return ui32_found;
}

/* the WAD as the ESP32 loaded it: its name for Doom from its levels */
void files_init(void)
{
/* local variables */
    const volatile uint32_t *pui32_info;
    char ac_card[WADINFO_NAME_MAX];

/* start values */
    pui32_info = (const volatile uint32_t *)(SDRAM_UNCACHED | WADINFO_BASE);
    memset(ac_card, 0, sizeof(ac_card));
    memset(g_as_file, 0, sizeof(g_as_file));
/* no WAD: Doom says it found no game */
    g_ac_iwad[0] = '\0';
    if (pui32_info[0] == WADINFO_MAGIC)
    {
        memcpy(ac_card, (const void *)(WADINFO_BASE + WADINFO_NAME), WADINFO_NAME_MAX - ONE);
/* Doom II and the two Final Doom games, Ultimate Doom, Doom, the shareware episode */
        if (has_lump("MAP01") == YES)
        {
            strcpy(g_ac_iwad, "doom2.wad");
            g_pc_save = "D2";
/* the Final Doom games by their file name */
            if (strncmp(ac_card, "PLUTONIA", strlen("PLUTONIA")) == 0)
            {
                strcpy(g_ac_iwad, "plutonia.wad");
                g_pc_save = "PL";
            }
/* TNT: Evilution */
            else if (strncmp(ac_card, "TNT", strlen("TNT")) == 0)
            {
                strcpy(g_ac_iwad, "tnt.wad");
                g_pc_save = "TN";
            }
        }
/* episode 4: Ultimate Doom */
        else if (has_lump("E4M1") == YES)
        {
            strcpy(g_ac_iwad, "doomu.wad");
            g_pc_save = "DU";
        }
/* episodes 2 and 3: the registered game */
        else if (has_lump("E2M1") == YES)
        {
            strcpy(g_ac_iwad, "doom.wad");
            g_pc_save = "DM";
        }
/* only episode 1: the shareware */
        else
        {
            strcpy(g_ac_iwad, "doom1.wad");
            g_pc_save = "D1";
        }
/* the demos play on this engine */
        demos_as_110();
    }
}

/* the WAD's name as Doom looks for it, "" when there is none */
const char *files_iwad(void)
{
    return g_ac_iwad;
}

/* the mailbox: one request, wait for the answer; the result (MBOX_*) */
static int32_t mbox_request(uint32_t ui32_op, const char *pc_name83, uint32_t ui32_len, uint32_t *pui32_len,
                            uint32_t *pui32_size)
{
/* local variables */
    volatile uint32_t *pui32_box;
    volatile uint8_t *pui8_name;
    uint32_t ui32_index;
    uint64_t ui64_until;
/* the result */
    int32_t i32_result;

/* start values */
    pui32_box = (volatile uint32_t *)(SDRAM_UNCACHED | MBOX_BASE);
    pui8_name = (volatile uint8_t *)(SDRAM_UNCACHED | MBOX_BASE | MBOX_NAME);
    ui32_index = 0;
/* the request block */
    ui64_until = 0;
    i32_result = MBOX_EIO;
    for (ui32_index = 0; ui32_index < MBOX_NAME_MAX; ui32_index++)
    {
/* the name, NUL padded */
        pui8_name[ui32_index] = 0;
    }
    for (ui32_index = 0; (ui32_index < (MBOX_NAME_MAX - ONE)) && (pc_name83[ui32_index] != '\0'); ui32_index++)
    {
        pui8_name[ui32_index] = (uint8_t)pc_name83[ui32_index];
    }
/* what is asked for, how much */
    pui32_box[MBOX_OP / WORD_BYTES] = ui32_op;
    pui32_box[MBOX_LEN / WORD_BYTES] = ui32_len;
/* no answer yet */
    pui32_box[MBOX_RESULT / WORD_BYTES] = (uint32_t)MBOX_EIO;
    IO_REG(R_MBOX) = MBOX_PENDING;
    ui64_until = time_us() + MBOX_TIMEOUT_US;
/* the ESP32 clears the request when it is done */
    while (((IO_REG(R_MBOX) & MBOX_PENDING) != 0) && (time_us() < ui64_until))
    {
    }
    if ((IO_REG(R_MBOX) & MBOX_PENDING) == 0)
    {
        i32_result = (int32_t)pui32_box[MBOX_RESULT / WORD_BYTES];
/* the bytes in the buffer, the file's size */
        *pui32_len = pui32_box[MBOX_LEN / WORD_BYTES];
        *pui32_size = pui32_box[MBOX_SIZE / WORD_BYTES];
    }
    return i32_result;
}

/* bytes out of the file buffer (uncached: the ESP32 wrote them) */
static void xfer_get(uint8_t *pui8_dst, uint32_t ui32_offset, uint32_t ui32_len)
{
/* local variables */
    const volatile uint8_t *pui8_src;
    uint32_t ui32_index;

/* start values */
    pui8_src = (const volatile uint8_t *)(SDRAM_UNCACHED | XFER_BASE);
    ui32_index = 0;
/* byte by byte (the destination may lie anywhere) */
    for (ui32_index = 0; ui32_index < ui32_len; ui32_index++)
    {
        pui8_dst[ui32_index] = pui8_src[ui32_offset + ui32_index];
    }
}

/* read a file: at most ui32_max bytes (0 = all) into a new buffer; its whole size; MBOX_* */
static int32_t read_part(const char *pc_name83, uint32_t ui32_max, uint8_t **ppui8_data, uint32_t *pui32_have,
                         uint32_t *pui32_size)
{
/* local variables */
    uint32_t ui32_len;
    uint32_t ui32_size;
    uint8_t *pui8_data;
    int32_t i32_result;

/* start values */
    ui32_len = 0;
    ui32_size = 0;
    pui8_data = NULL;
/* the ESP32 puts the bytes into the file buffer */
    i32_result = mbox_request(MBOX_OP_READ, pc_name83, ui32_max, &ui32_len, &ui32_size);
    if (i32_result == MBOX_OK)
    {
        pui8_data = (uint8_t *)malloc(ui32_size + ONE);
/* no memory for the file */
        if (pui8_data == NULL)
        {
            i32_result = MBOX_ETOOBIG;
        }
        else
        {
/* the bytes out of the uncached buffer */
            xfer_get(pui8_data, 0, ui32_len);
        }
    }
    *ppui8_data = pui8_data;
    *pui32_have = ui32_len;
/* the results */
    *pui32_size = ui32_size;
    return i32_result;
}

/* the ESP32 file service: a whole file into a new buffer */
int32_t files_read(const char *pc_name83, uint8_t **ppui8_data, uint32_t *pui32_len)
{
/* local variables */
    uint32_t ui32_size;
    int32_t i32_result;

/* start values */
    ui32_size = 0;
    i32_result = read_part(pc_name83, 0, ppui8_data, pui32_len, &ui32_size);
    return i32_result;
}

/* the ESP32 file service: a whole file written */
int32_t files_write(const char *pc_name83, const uint8_t *pui8_data, uint32_t ui32_len)
{
/* local variables */
    volatile uint8_t *pui8_dst;
    uint32_t ui32_index;
    uint32_t ui32_done;
/* the result */
    uint32_t ui32_size;
    int32_t i32_result;

/* start values */
    pui8_dst = (volatile uint8_t *)(SDRAM_UNCACHED | XFER_BASE);
    ui32_index = 0;
    ui32_done = 0;
/* too large for the file buffer */
    ui32_size = 0;
    i32_result = MBOX_ETOOBIG;
    if (ui32_len <= XFER_MAX)
    {
/* byte by byte into the uncached buffer */
        for (ui32_index = 0; ui32_index < ui32_len; ui32_index++)
        {
            pui8_dst[ui32_index] = pui8_data[ui32_index];
        }
        i32_result = mbox_request(MBOX_OP_WRITE, pc_name83, ui32_len, &ui32_done, &ui32_size);
    }
/* MBOX_OK or an error */
    return i32_result;
}

/* Doom's file name -> the 8.3 name on the card */
static void card_name(const char *pc_path, char ac_out[NAME83_LEN])
{
/* local variables */
    const char *pc_base;
    const char *pc_dot;
    uint32_t ui32_len;
/* the characters */
    uint32_t ui32_index;
    char c_char;

/* start values: the part after the last folder separator */
    pc_base = strrchr(pc_path, '/');
    pc_base = (pc_base == NULL) ? pc_path : pc_base + ONE_I;
    pc_dot = NULL;
/* nothing yet */
    ui32_len = 0;
    ui32_index = 0;
    c_char = '\0';
/* the settings */
    if (strcmp(pc_base, ".doomrc") == 0)
    {
        strcpy(ac_out, "LDOOM.CFG");
    }
/* a saved game: the game's letters */
    else if ((strncmp(pc_base, "doomsav", SAVE_PREFIX_LEN) == 0) && (pc_base[SAVE_DIGIT] != '\0'))
    {
        strcpy(ac_out, g_pc_save);
        strcat(ac_out, "SAV");
/* the slot's digit */
        ui32_len = strlen(ac_out);
        ac_out[ui32_len] = pc_base[SAVE_DIGIT];
        ac_out[ui32_len + ONE] = '\0';
/* the extension */
        strcat(ac_out, ".DSG");
    }
/* another name: upper case, 8.3 */
    else
    {
        pc_dot = strchr(pc_base, '.');
        for (ui32_index = 0; (pc_base[ui32_index] != '\0') && (&pc_base[ui32_index] != pc_dot) && (ui32_len < BASE_MAX); ui32_index++)
        {
/* upper case */
            c_char = pc_base[ui32_index];
            ac_out[ui32_len] = ((c_char >= 'a') && (c_char <= 'z')) ? (char)(c_char - 'a' + 'A') : c_char;
            ui32_len++;
        }
/* the extension after the dot */
        if (pc_dot != NULL)
        {
            ac_out[ui32_len] = '.';
            ui32_len++;
/* at most three characters */
            for (ui32_index = ONE_I; (pc_dot[ui32_index] != '\0') && (ui32_index <= EXT_MAX); ui32_index++)
            {
                c_char = pc_dot[ui32_index];
                ac_out[ui32_len] = ((c_char >= 'a') && (c_char <= 'z')) ? (char)(c_char - 'a' + 'A') : c_char;
/* the next place */
                ui32_len++;
            }
        }
        ac_out[ui32_len] = '\0';
    }
}

/* Doom's name is the WAD's */
static uint32_t is_wad(const char *pc_path)
{
/* local variables */
    const char *pc_base;
    uint32_t ui32_is;

/* start values: the part after the last folder separator */
    pc_base = strrchr(pc_path, '/');
    pc_base = (pc_base == NULL) ? pc_path : pc_base + ONE_I;
    ui32_is = NO;
/* the WAD's name */
    if ((g_ac_iwad[0] != '\0') && (strcmp(pc_base, g_ac_iwad) == 0))
    {
        ui32_is = YES;
    }
    return ui32_is;
}

/* the file of a descriptor, NULL when it is not open */
static file_t *file_of(int32_t i32_fd)
{
/* local variables */
    file_t *ps_file;

/* start values */
    ps_file = NULL;
    if ((i32_fd >= FD_FIRST) && (i32_fd < (FD_FIRST + MAX_FILES)) && (g_as_file[i32_fd - FD_FIRST].ui32_kind != K_FREE))
    {
        ps_file = &g_as_file[i32_fd - FD_FIRST];
    }
/* NULL or the file */
    return ps_file;
}

/* the rest of a file that came in its first part only */
static int32_t read_rest(file_t *ps_file)
{
/* local variables */
    uint8_t *pui8_data;
    uint32_t ui32_have;
    uint32_t ui32_size;
/* the result */
    int32_t i32_result;

/* start values */
    pui8_data = NULL;
    ui32_have = 0;
    ui32_size = 0;
/* the whole file now */
    i32_result = read_part(ps_file->ac_name, 0, &pui8_data, &ui32_have, &ui32_size);
/* the whole file replaces the first part */
    if (i32_result == MBOX_OK)
    {
        free(ps_file->pui8_data);
        ps_file->pui8_data = pui8_data;
/* all of it is here now */
        ps_file->ui32_have = ui32_have;
        ps_file->ui32_size = ui32_have;
    }
    return i32_result;
}

/* access(): only the WAD exists for Doom's game search */
int access(const char *pc_path, int i32_mode)
{
/* local variables */
    int32_t i32_result;

/* start values */
    i32_result = MINUS_ONE;
    (void)i32_mode;
    if (is_wad(pc_path) == YES)
    {
/* the descriptor is free again afterwards */
        i32_result = 0;
    }
    else
    {
        errno = ENOENT;
    }
/* 0 or -1 */
    return (int)i32_result;
}

/* open(): a descriptor, or -1 */
int32_t files_open(const char *pc_path, int32_t i32_flags)
{
/* local variables */
    file_t *ps_file;
    int32_t i32_slot;
    int32_t i32_fd;
/* the WAD's length */
    uint32_t ui32_len;

/* start values */
    ps_file = NULL;
    i32_slot = 0;
    i32_fd = MINUS_ONE;
/* no WAD yet */
    ui32_len = 0;
/* a free place */
    for (i32_slot = 0; (i32_slot < MAX_FILES) && (ps_file == NULL); i32_slot++)
    {
        if (g_as_file[i32_slot].ui32_kind == K_FREE)
        {
            ps_file = &g_as_file[i32_slot];
/* its descriptor */
            i32_fd = FD_FIRST + i32_slot;
        }
    }
    if (ps_file == NULL)
    {
        errno = EMFILE;
    }
/* the WAD: its bytes in the SDRAM */
    else if (is_wad(pc_path) == YES)
    {
        memset(ps_file, 0, sizeof(*ps_file));
        ps_file->ui32_kind = K_WAD;
/* the WAD's bytes, its length from its description */
        ps_file->pui8_data = (uint8_t *)WAD_BASE;
        ui32_len = ((const volatile uint32_t *)(SDRAM_UNCACHED | WADINFO_BASE))[WADINFO_LEN / WORD_BYTES];
        ps_file->ui32_have = ui32_len;
/* the whole file is here */
        ps_file->ui32_size = ui32_len;
    }
/* written: collected in memory */
    else if ((i32_flags & O_ACCMODE) != O_RDONLY)
    {
        memset(ps_file, 0, sizeof(*ps_file));
        card_name(pc_path, ps_file->ac_name);
/* a first buffer */
        ps_file->pui8_data = (uint8_t *)malloc(WRITE_START);
        ps_file->ui32_cap = WRITE_START;
        ps_file->ui32_kind = K_WRITE;
/* no memory */
        if (ps_file->pui8_data == NULL)
        {
            ps_file->ui32_kind = K_FREE;
            errno = ENOMEM;
/* no descriptor */
            i32_fd = MINUS_ONE;
        }
    }
/* read: its first part from the card */
    else
    {
        memset(ps_file, 0, sizeof(*ps_file));
        card_name(pc_path, ps_file->ac_name);
/* the first part of the file */
        if (read_part(ps_file->ac_name, FIRST_PART, &ps_file->pui8_data, &ps_file->ui32_have, &ps_file->ui32_size) == MBOX_OK)
        {
            ps_file->ui32_kind = K_READ;
        }
        else
        {
/* no such file */
            free(ps_file->pui8_data);
            errno = ENOENT;
            i32_fd = MINUS_ONE;
        }
    }
/* the descriptor or -1 */
    return i32_fd;
}

/* read(): bytes read, -1 on an error */
int32_t files_read_fd(int32_t i32_fd, uint8_t *pui8_buf, uint32_t ui32_len)
{
/* local variables */
    file_t *ps_file;
    uint32_t ui32_left;
    int32_t i32_result;

/* start values */
    ps_file = file_of(i32_fd);
    ui32_left = 0;
    i32_result = MINUS_ONE;
/* not for a file being written */
    if ((ps_file != NULL) && (ps_file->ui32_kind != K_WRITE))
    {
/* past the part that is here: the whole file first */
        if (((ps_file->ui32_pos + ui32_len) > ps_file->ui32_have) && (ps_file->ui32_have < ps_file->ui32_size))
        {
            read_rest(ps_file);
        }
        ui32_left = (ps_file->ui32_pos < ps_file->ui32_have) ? (ps_file->ui32_have - ps_file->ui32_pos) : 0;
/* at most what is left */
        if (ui32_len > ui32_left)
        {
            ui32_len = ui32_left;
        }
        memcpy(pui8_buf, ps_file->pui8_data + ps_file->ui32_pos, ui32_len);
/* the position moves on */
        ps_file->ui32_pos += ui32_len;
        i32_result = (int32_t)ui32_len;
    }
    return i32_result;
}

/* write(): bytes written, -1 on an error */
int32_t files_write_fd(int32_t i32_fd, const uint8_t *pui8_buf, uint32_t ui32_len)
{
/* local variables */
    file_t *ps_file;
    uint8_t *pui8_new;
    uint32_t ui32_cap;
/* the result */
    int32_t i32_result;

/* start values */
    ps_file = file_of(i32_fd);
    pui8_new = NULL;
    ui32_cap = 0;
/* -1 until written */
    i32_result = MINUS_ONE;
    if ((ps_file != NULL) && (ps_file->ui32_kind == K_WRITE))
    {
/* the buffer grows by doubling */
        ui32_cap = ps_file->ui32_cap;
        while ((ps_file->ui32_pos + ui32_len) > ui32_cap)
        {
            ui32_cap *= GROW;
        }
/* a larger buffer */
        if (ui32_cap != ps_file->ui32_cap)
        {
            pui8_new = (uint8_t *)realloc(ps_file->pui8_data, ui32_cap);
            if (pui8_new != NULL)
            {
/* the larger buffer */
                ps_file->pui8_data = pui8_new;
                ps_file->ui32_cap = ui32_cap;
            }
        }
        if ((ps_file->ui32_pos + ui32_len) <= ps_file->ui32_cap)
        {
/* the bytes in */
            memcpy(ps_file->pui8_data + ps_file->ui32_pos, pui8_buf, ui32_len);
            ps_file->ui32_pos += ui32_len;
            if (ps_file->ui32_pos > ps_file->ui32_size)
            {
/* the file grows */
                ps_file->ui32_size = ps_file->ui32_pos;
            }
            i32_result = (int32_t)ui32_len;
        }
    }
    return i32_result;
}

/* lseek(): the new position, -1 on an error */
int32_t files_lseek(int32_t i32_fd, int32_t i32_offset, int32_t i32_whence)
{
/* local variables */
    file_t *ps_file;
    int32_t i32_result;

/* start values */
    ps_file = file_of(i32_fd);
    i32_result = MINUS_ONE;
    if (ps_file != NULL)
    {
/* from the start, from here, from the end */
        if (i32_whence == SEEK_SET)
        {
            i32_result = i32_offset;
        }
        else if (i32_whence == SEEK_CUR)
        {
/* from the position */
            i32_result = (int32_t)ps_file->ui32_pos + i32_offset;
        }
        else
        {
            i32_result = (int32_t)ps_file->ui32_size + i32_offset;
        }
/* before the start: refused */
        if (i32_result < 0)
        {
            i32_result = MINUS_ONE;
        }
        else
        {
/* the new position */
            ps_file->ui32_pos = (uint32_t)i32_result;
        }
    }
    return i32_result;
}

/* the file's length, -1 when not open */
int32_t files_size(int32_t i32_fd)
{
/* local variables */
    file_t *ps_file;
    int32_t i32_result;

/* start values */
    ps_file = file_of(i32_fd);
    i32_result = MINUS_ONE;
    if (ps_file != NULL)
    {
/* the length */
        i32_result = (int32_t)ps_file->ui32_size;
    }
    return i32_result;
}

/* close(): a written file goes to the card; 0, or -1 on an error */
int32_t files_close(int32_t i32_fd)
{
/* local variables */
    file_t *ps_file;
    int32_t i32_result;

/* start values */
    ps_file = file_of(i32_fd);
    i32_result = MINUS_ONE;
    if (ps_file != NULL)
    {
/* a written file goes to the card */
        i32_result = 0;
        if (ps_file->ui32_kind == K_WRITE)
        {
            if (files_write(ps_file->ac_name, ps_file->pui8_data, ps_file->ui32_size) != MBOX_OK)
            {
/* not saved: an error */
                i32_result = MINUS_ONE;
                errno = EIO;
            }
        }
/* the WAD's bytes are not ours to free */
        if (ps_file->ui32_kind != K_WAD)
        {
            free(ps_file->pui8_data);
        }
        ps_file->ui32_kind = K_FREE;
    }
/* 0 or -1 */
    return i32_result;
}
