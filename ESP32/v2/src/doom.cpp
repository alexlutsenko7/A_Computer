/* doom.cpp -- LDoom (id Software's Doom on the FPGA's RISC-V CPU, LDoom/10cl025) */
/* */
/* The machine is a small computer that runs Doom's original program (from its ROM area in the */
/* flash); the ESP32 gives it the game's data and its files (LDoom/10cl025/sw/common/ldoom_hw.h): */
/* - the WAD file into the SDRAM at WAD_BASE (the CPU held in reset meanwhile), its length and */
/* name at WADINFO_BASE, then MCTL = run + WAD loaded */
/* - the mailbox (MBOX_BASE): the game asks to read or write a whole file (its settings */
/* LDOOM.CFG, its saved games xxSAVn.DSG) in the WAD's folder; MSTAT bit 0 = a request waits, */
/* MCLR bit 0 = done. A read brings at most the length asked for (the size is told too). */
/* - Print Screen: MCTL bit 29 holds the game before its next frame; the frame shown and its */
/* palette are at SHOT_BASE. */
/* Memory goes through cart.cpp's memory commands (256 KB pages: MCTL bits 6:0). */
#include <stdlib.h>
#include "hw.h"
#include "hal.h"
/* this module's header, the memory port, strings, the card, the screenshot file */
#include "doom.h"
#include "cart.h"
#include "util.h"
#include "fat.h"
#include "shot.h"

/* yes, and one as an unsigned number */
#define YES 1
#define ONE 1u
/* MCTL: the CPU runs, a WAD is loaded, the game is held; the page field starts at bit 0 */
#define MC_RUN 0x80000000u
#define MC_WAD 0x40000000u
#define MC_HOLD 0x20000000u
#define MC_PAGE_LSB 0u
/* MSTAT / MCLR bit 0: the mailbox */
#define ST_MBOX 1u
/* the machine's SDRAM: the WAD and its description, the mailbox, the file buffer, the screenshot block */
#define WAD_BASE 0x00C00000u
#define WAD_MAX 0x01400000u
#define WADINFO_BASE 0x00BFF000u
#define WADINFO_MAGIC 0x49444157u
#define WADINFO_LEN 4u
#define WADINFO_NAME 8u
#define WADINFO_NAME_MAX 16u
#define MBOX_BASE 0x00A60000u
#define MBOX_OP 0u
#define MBOX_LEN 4u
#define MBOX_RESULT 8u
#define MBOX_SIZE 12u
#define MBOX_NAME 16u
#define MBOX_NAME_MAX 16u
#define XFER_BASE 0x00A61000u
#define XFER_MAX 0x0009F000u
#define SHOT_BASE (MBOX_BASE + 0x400u)
#define SHOT_MAGIC 0x544F4853u
#define SHOT_FRAME 4u
#define SHOT_PAL 8u
/* mailbox requests and results */
#define OP_READ 1u
#define OP_WRITE 2u
#define R_OK 0
#define R_ENOFILE (-1)
#define R_EIO (-2)
#define R_ETOOBIG (-3)
/* a WAD's magic: "IWAD" or "PWAD" (the last three bytes) */
#define WAD_MAGIC_LEN 4
/* bytes of a word; bits of a byte */
#define WORD_BYTES 4u
#define BYTE_BITS 8u
#define BYTE_MASK 0xFFu
/* the WAD is written in pieces of this size, between them the progress is shown */
#define LOAD_PIECE 0x40000u
/* the picture */
#define PIC_W 320
#define PIC_H 200
#define PAL_ENTRIES 256u
#define RGB_RED 0
#define RGB_GREEN 1
#define RGB_BLUE 2
/* the game reaches its next frame within this time (ms) after the hold is set */
#define HOLD_WAIT_MS 120u
/* 8.3 names: base, extension */
#define BASE_LEN 8
#define EXT_LEN 3
#define DOT '.'
/* a console line */
#define LOG_LEN 64

/* the file found by name in the folder: its cluster and size */
typedef struct
{
    const char *pc_name11;
    uint32_t ui32_clus;
    uint32_t ui32_size;
/* found */
    int32_t i32_found;
} find_t;

/* the WAD's folder, its name; loaded */
static uint32_t g_ui32_dir = 0;
static char g_ac_name[NAME_BUF_LEN];
static int32_t g_i32_on = 0;

/* a 32-bit word of the machine's SDRAM (little endian) */
static uint32_t peek32(uint32_t ui32_addr)
{
/* local variables */
    uint32_t ui32_value;
    uint32_t ui32_index;

/* start values */
    ui32_value = 0;
    ui32_index = 0;
    for (ui32_index = 0; ui32_index < WORD_BYTES; ui32_index++)
    {
/* the byte in its place */
        ui32_value |= (uint32_t)cart_peek(ui32_addr + ui32_index) << (ui32_index * BYTE_BITS);
    }
    return ui32_value;
}

/* a 32-bit word into the SDRAM */
static void poke32(uint32_t ui32_addr, uint32_t ui32_value)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = 0;
    for (ui32_index = 0; ui32_index < WORD_BYTES; ui32_index++)
    {
        cart_poke(ui32_addr + ui32_index, (uint8_t)((ui32_value >> (ui32_index * BYTE_BITS)) & BYTE_MASK));
    }
}

/* the directory scan: the entry with the 8.3 name, or with the cluster */
static int32_t find_cb(const DIRENT *ps_entry, void *p_ctx)
{
/* local variables */
    find_t *ps_find;
    int32_t i32_stop;

/* start values */
    ps_find = (find_t *)p_ctx;
    i32_stop = 0;
    if ((ps_entry->ui8_attr & ATTR_DIR) == 0)
    {
/* by name, or by cluster */
        if (((ps_find->pc_name11 != NULL) && (u_memcmp(ps_entry->ac_sname, ps_find->pc_name11, FAT_NAME11_LEN) == 0)) ||
            ((ps_find->pc_name11 == NULL) && (ps_entry->ui32_clus == ps_find->ui32_clus)))
        {
            ps_find->ui32_clus = ps_entry->ui32_clus;
/* its length */
            ps_find->ui32_size = ps_entry->ui32_size;
            ps_find->i32_found = YES;
            i32_stop = YES;
        }
    }
/* non-zero stops the scan */
    return i32_stop;
}

/* "NAME.EXT" -> "NAME    EXT" (upper case) */
static void to_name11(const char *pc_name, char ac_name11[FAT_NAME11_LEN])
{
/* local variables */
    int32_t i32_in;
    int32_t i32_out;
    char c_char;

/* start values */
    i32_in = 0;
    i32_out = 0;
    c_char = '\0';
/* blanks first */
    u_memset(ac_name11, ' ', FAT_NAME11_LEN);
/* the base name */
    while ((pc_name[i32_in] != '\0') && (pc_name[i32_in] != DOT) && (i32_out < BASE_LEN))
    {
        c_char = pc_name[i32_in];
        ac_name11[i32_out] = ((c_char >= 'a') && (c_char <= 'z')) ? (char)(c_char - 'a' + 'A') : c_char;
/* the next character */
        i32_in++;
        i32_out++;
    }
/* the extension after the dot */
    while ((pc_name[i32_in] != '\0') && (pc_name[i32_in] != DOT))
    {
        i32_in++;
    }
    if (pc_name[i32_in] == DOT)
    {
/* past the dot */
        i32_in++;
    }
    i32_out = BASE_LEN;
    while ((pc_name[i32_in] != '\0') && (i32_out < (BASE_LEN + EXT_LEN)))
    {
/* upper case */
        c_char = pc_name[i32_in];
        ac_name11[i32_out] = ((c_char >= 'a') && (c_char <= 'z')) ? (char)(c_char - 'a' + 'A') : c_char;
        i32_in++;
/* the next place */
        i32_out++;
    }
}

/* load the WAD file and start Doom */
int32_t doom_load(uint32_t ui32_dir, uint32_t ui32_clus, const char *pc_name, doom_progress_fn pf_progress)
{
/* local variables */
    find_t s_find;
    FFILE *ps_file;
    uint8_t aui8_magic[WAD_MAGIC_LEN];
/* bytes written so far, the piece */
    uint32_t ui32_done;
    uint32_t ui32_piece;
    uint32_t ui32_index;
/* a character */
    int32_t i32_char;
    int32_t i32_result;
/* the load's start (TIMER), the console line about it */
    uint32_t ui32_t0;
    char ac_line[LOG_LEN];
    char *pc_end;

/* start values: the file's real size from the folder (the list keeps 22 bits of it) */
    u_memset(&s_find, 0, sizeof(s_find));
    s_find.ui32_clus = ui32_clus;
    ps_file = (FFILE *)malloc(sizeof(FFILE));
/* nothing done yet */
    ui32_done = 0;
    ui32_piece = 0;
    ui32_index = 0;
/* no character yet */
    i32_char = 0;
    i32_result = FAT_EIO;
/* no time yet */
    ui32_t0 = 0;
    pc_end = ac_line;
    if ((ps_file != NULL) && (fat_list(ui32_dir, find_cb, &s_find) == FAT_OK) && (s_find.i32_found != 0))
    {
/* found */
        i32_result = DOOM_OK;
    }
    if ((i32_result == DOOM_OK) && (s_find.ui32_size > WAD_MAX))
    {
        i32_result = DOOM_ESIZE;
    }
/* "IWAD" or "PWAD" */
    if (i32_result == DOOM_OK)
    {
        ff_open(ps_file, s_find.ui32_clus, s_find.ui32_size);
        for (ui32_index = 0; ui32_index < WAD_MAGIC_LEN; ui32_index++)
        {
/* the magic's bytes */
            i32_char = ff_getc(ps_file);
            aui8_magic[ui32_index] = (uint8_t)i32_char;
        }
        if ((i32_char < 0) || (u_memcmp(&aui8_magic[ONE], "WAD", WAD_MAGIC_LEN - ONE) != 0) ||
/* IWAD or PWAD */
            ((aui8_magic[0] != 'I') && (aui8_magic[0] != 'P')))
        {
            i32_result = DOOM_EBAD;
        }
        ff_seek(ps_file, 0);
    }
/* the CPU stops; the file goes in piece by piece */
    if (i32_result == DOOM_OK)
    {
        g_i32_on = 0;
        MCTL = 0;
/* the CPU held */
        cart_begin(MC_PAGE_LSB, 0);
        ui32_t0 = TIMER;
        while ((ui32_done < s_find.ui32_size) && (i32_result == DOOM_OK))
        {
            ui32_piece = s_find.ui32_size - ui32_done;
/* the last piece may be smaller */
            if (ui32_piece > LOAD_PIECE)
            {
                ui32_piece = LOAD_PIECE;
            }
            if (cart_load(ps_file, WAD_BASE + ui32_done, ui32_piece) != FAT_OK)
            {
/* the card failed */
                i32_result = FAT_EIO;
            }
            ui32_done += ui32_piece;
            if (pf_progress != NULL)
            {
/* how far */
                pf_progress(ui32_done, s_find.ui32_size);
            }
        }
    }
/* its description, the mailbox empty, then the CPU runs */
    if (i32_result == DOOM_OK)
    {
/* the console: how long the load took */
        pc_end = u_strcpy(ac_line, "LDoom: WAD loaded, ");
        pc_end = u_utoa(pc_end, s_find.ui32_size);
        pc_end = u_strcpy(pc_end, " bytes in ");
        pc_end = u_utoa(pc_end, (TIMER - ui32_t0) / CLK_PER_MS);
        u_strcpy(pc_end, " ms");
        log_line(ac_line);
        poke32(WADINFO_BASE, WADINFO_MAGIC);
        poke32(WADINFO_BASE + WADINFO_LEN, s_find.ui32_size);
/* the name, NUL padded, upper case */
        for (ui32_index = 0; ui32_index < WADINFO_NAME_MAX; ui32_index++)
        {
            cart_poke(WADINFO_BASE + WADINFO_NAME + ui32_index, 0);
        }
        for (ui32_index = 0; (pc_name[ui32_index] != '\0') && (ui32_index < (WADINFO_NAME_MAX - ONE)); ui32_index++)
        {
/* upper case */
            i32_char = pc_name[ui32_index];
            cart_poke(WADINFO_BASE + WADINFO_NAME + ui32_index, (uint8_t)(((i32_char >= 'a') && (i32_char <= 'z')) ? (i32_char - 'a' + 'A') : i32_char));
        }
        poke32(SHOT_BASE, 0);
/* the game's files are in this folder */
        g_ui32_dir = ui32_dir;
        u_strncpy(g_ac_name, pc_name, NAME_BUF_LEN - YES);
        MCLR = ST_MBOX;
/* the CPU runs */
        MCTL = MC_RUN | MC_WAD;
        cart_begin(MC_PAGE_LSB, MC_RUN | MC_WAD);
        g_i32_on = YES;
    }
/* the buffer back */
    if (ps_file != NULL)
    {
        free(ps_file);
    }
    return i32_result;
}

/* a read request: the file's first bytes (or all) into the file buffer */
static int32_t serve_read(const char ac_name11[FAT_NAME11_LEN], uint32_t ui32_max)
{
/* local variables */
    find_t s_find;
    FFILE *ps_file;
    uint32_t ui32_len;
/* the result */
    int32_t i32_result;

/* start values */
    u_memset(&s_find, 0, sizeof(s_find));
    s_find.pc_name11 = ac_name11;
    ps_file = (FFILE *)malloc(sizeof(FFILE));
/* nothing read yet */
    ui32_len = 0;
    i32_result = R_EIO;
    if ((ps_file != NULL) && (fat_list(g_ui32_dir, find_cb, &s_find) == FAT_OK))
    {
/* not there */
        i32_result = R_ENOFILE;
        if ((s_find.i32_found != 0) && (s_find.ui32_size > XFER_MAX))
        {
            i32_result = R_ETOOBIG;
        }
/* its first bytes, or all */
        else if (s_find.i32_found != 0)
        {
            ui32_len = ((ui32_max != 0) && (ui32_max < s_find.ui32_size)) ? ui32_max : s_find.ui32_size;
            ff_open(ps_file, s_find.ui32_clus, s_find.ui32_size);
/* the bytes into the file buffer */
            i32_result = (cart_load(ps_file, XFER_BASE, ui32_len) == FAT_OK) ? R_OK : R_EIO;
            poke32(MBOX_BASE + MBOX_LEN, ui32_len);
            poke32(MBOX_BASE + MBOX_SIZE, s_find.ui32_size);
        }
    }
/* the buffer back */
    if (ps_file != NULL)
    {
        free(ps_file);
    }
    return i32_result;
}

/* a write request: the file buffer's bytes into a new file (an old one of the name goes first) */
static int32_t serve_write(const char ac_name11[FAT_NAME11_LEN], uint32_t ui32_len)
{
/* local variables */
    FWFILE *ps_file;
    uint32_t ui32_index;
    int32_t i32_result;

/* start values */
    ps_file = (FWFILE *)malloc(sizeof(FWFILE));
    ui32_index = 0;
    i32_result = R_EIO;
/* the file */
    if ((ps_file != NULL) && (ui32_len <= XFER_MAX))
    {
/* an old file of the name goes first (FAT_OK also when there is none) */
        if ((fat_delete(g_ui32_dir, ac_name11) == FAT_OK) && (fw_create(ps_file, g_ui32_dir, ac_name11) == FAT_OK))
        {
            i32_result = R_OK;
            for (ui32_index = 0; (ui32_index < ui32_len) && (i32_result == R_OK); ui32_index++)
            {
/* byte by byte out of the file buffer */
                if (fw_putc(ps_file, cart_peek(XFER_BASE + ui32_index)) != FAT_OK)
                {
                    i32_result = R_EIO;
                }
            }
            if (i32_result == R_OK)
            {
/* closed: its directory entry */
                i32_result = (fw_close(ps_file) == FAT_OK) ? R_OK : R_EIO;
            }
            else
            {
                fw_discard(ps_file);
            }
        }
    }
/* the buffer back */
    if (ps_file != NULL)
    {
        free(ps_file);
    }
    return i32_result;
}

/* main loop: the game's file requests */
void doom_service(void)
{
/* local variables */
    char ac_name[MBOX_NAME_MAX + ONE];
    char ac_name11[FAT_NAME11_LEN];
    uint32_t ui32_op;
/* the length asked for */
    uint32_t ui32_len;
    uint32_t ui32_index;
    int32_t i32_result;

/* start values */
    ui32_op = 0;
    ui32_len = 0;
    ui32_index = 0;
/* not done yet */
    i32_result = R_EIO;
    if ((g_i32_on != 0) && ((MCTL & ST_MBOX) != 0))
    {
/* the request: what, how much, which file */
        ui32_op = peek32(MBOX_BASE + MBOX_OP);
        ui32_len = peek32(MBOX_BASE + MBOX_LEN);
        for (ui32_index = 0; ui32_index < MBOX_NAME_MAX; ui32_index++)
        {
/* the 8.3 name the game sent */
            ac_name[ui32_index] = (char)cart_peek(MBOX_BASE + MBOX_NAME + ui32_index);
        }
        ac_name[MBOX_NAME_MAX] = '\0';
        to_name11(ac_name, ac_name11);
/* read or write */
        if (ui32_op == OP_READ)
        {
            i32_result = serve_read(ac_name11, ui32_len);
        }
        else if (ui32_op == OP_WRITE)
        {
/* written */
            i32_result = serve_write(ac_name11, ui32_len);
        }
/* the answer, then the request is done */
        poke32(MBOX_BASE + MBOX_RESULT, (uint32_t)i32_result);
        MCLR = ST_MBOX;
    }
}

/* the WAD's name while one is loaded */
int32_t doom_status(char *pc_text)
{
/* local variables */
    int32_t i32_result;

/* start values */
    i32_result = 0;
    if (g_i32_on != 0)
    {
        u_strcpy(pc_text, g_ac_name);
/* loaded */
        i32_result = DOOM_WAD_IN;
    }
    return i32_result;
}

/* Print Screen: the game held, the frame shown and its palette as a BMP */
int32_t doom_screenshot(uint32_t ui32_dir, const char ac_name11[FAT_NAME11_LEN])
{
/* local variables */
    uint8_t (*paui8_pal)[SHOT_RGB_LEN];
    uint8_t *pui8_row;
    uint32_t ui32_frame;
/* the end of the wait */
    uint32_t ui32_until;
    int32_t i32_y;
    int32_t i32_x;
/* the result of closing */
    int32_t i32_end;
    int32_t i32_result;

/* not static: RAM for the Bluetooth stack */
    paui8_pal = (uint8_t (*)[SHOT_RGB_LEN])malloc(SHOT_COLOURS_8BPP * SHOT_RGB_LEN);
    pui8_row = (uint8_t *)malloc(PIC_W);
    ui32_frame = 0;
/* no wait yet */
    ui32_until = 0;
    i32_y = PIC_H - YES;
    i32_x = 0;
/* nothing written yet */
    i32_end = FAT_OK;
    i32_result = FAT_EIO;
    if ((g_i32_on != 0) && (paui8_pal != NULL) && (pui8_row != NULL))
    {
/* the game stops before its next frame; the frame on the screen stays */
        cart_begin(MC_PAGE_LSB, MC_RUN | MC_WAD | MC_HOLD);
        MCTL = MC_RUN | MC_WAD | MC_HOLD;
        ui32_until = TIMER + (HOLD_WAIT_MS * CLK_PER_MS);
/* the game reaches its next frame and waits */
        while ((int32_t)(TIMER - ui32_until) < 0)
        {
        }
        if (peek32(SHOT_BASE) == SHOT_MAGIC)
        {
            ui32_frame = peek32(SHOT_BASE + SHOT_FRAME);
/* the palette as the game left it */
            for (i32_x = 0; i32_x < (int32_t)PAL_ENTRIES; i32_x++)
            {
                paui8_pal[i32_x][RGB_RED] = cart_peek(SHOT_BASE + SHOT_PAL + ((uint32_t)i32_x * SHOT_RGB_LEN));
                paui8_pal[i32_x][RGB_GREEN] = cart_peek(SHOT_BASE + SHOT_PAL + ((uint32_t)i32_x * SHOT_RGB_LEN) + ONE);
/* blue */
                paui8_pal[i32_x][RGB_BLUE] = cart_peek(SHOT_BASE + SHOT_PAL + ((uint32_t)i32_x * SHOT_RGB_LEN) + ONE + ONE);
            }
/* the rows, bottom first */
            i32_result = shot_begin8(ui32_dir, ac_name11, PIC_W, PIC_H, paui8_pal);
            while ((i32_y >= 0) && (i32_result == FAT_OK))
            {
                for (i32_x = 0; i32_x < PIC_W; i32_x++)
                {
/* a row of the frame */
                    pui8_row[i32_x] = cart_peek(ui32_frame + ((uint32_t)i32_y * PIC_W) + (uint32_t)i32_x);
                }
                i32_result = shot_row(pui8_row);
                i32_y--;
            }
/* the file closed */
            i32_end = shot_end();
            if (i32_result == FAT_OK)
            {
                i32_result = i32_end;
            }
        }
/* the game goes on */
        cart_begin(MC_PAGE_LSB, MC_RUN | MC_WAD);
        MCTL = MC_RUN | MC_WAD;
    }
    if (paui8_pal != NULL)
    {
/* the buffers back */
        free(paui8_pal);
    }
    if (pui8_row != NULL)
    {
        free(pui8_row);
    }
/* DOOM_OK or an error */
    return i32_result;
}

/* back to the state after a start */
void doom_reset(void)
{
    u_memset(g_ac_name, 0, sizeof g_ac_name);
    g_ui32_dir = 0;
/* no WAD */
    g_i32_on = 0;
}
