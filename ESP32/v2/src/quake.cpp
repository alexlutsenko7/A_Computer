/* quake.cpp -- LQuake (id Software's Quake II on the FPGA's RISC-V CPU with drawing units, LQuake/10cl025) */
/* */
/* The machine runs Quake II's program (from its ROM area in the flash); the ESP32 gives it its files from */
/* the card's folder QUAKE2 (baseq2/pak0.pak, the settings, the saved games) through the mailbox */
/* (MBOX_BASE, the same place and words as LDoom's; MSTAT bit 0 = a request waits, MCLR bit 0 = done): */
/*   word 0 the request, word 1 the length (back: the bytes done), word 2 the result, word 3 the offset or */
/*   index (back: the file's size), from byte 16 the path (up to 47 characters, "/" between folders, 8.3 */
/*   names); the data in the transfer buffer (XFER_BASE, at most XFER_MAX bytes). */
/* Requests: 2 write a whole file (an old one of the name goes first), 3 read at an offset (length 0: only */
/* the size), 4 delete, 5 the folder's n-th file name (word 3 = n) into the buffer. The folders must exist */
/* (the card set has baseq2/save/current, save0 .. save14, scrnshot). */
/* The last file read stays open: reads further on follow its cluster chain onward. */
/* Memory goes through cart.cpp's memory commands (256 KB pages: MCTL bits 6:0). */
#include <stdlib.h>
#include "hw.h"
#include "hal.h"
/* this module's header, the memory port, strings, the card */
#include "quake.h"
#include "cart.h"
#include "util.h"
#include "fat.h"
#include "shot.h"

/* yes, and one as an unsigned number */
#define YES 1
#define ONE 1u
/* the machine word: the CPU runs, the game is held (Print Screen); the page field's lowest bit */
#define MC_RUN 0x80000000u
#define MC_HOLD 0x20000000u
#define MC_PAGE_LSB 0u
/* MSTAT / MCLR: a mailbox request */
#define ST_MBOX 1u
/* the mailbox and the transfer buffer (LDoom/10cl025/sw/common/ldoom_hw.h) */
#define MBOX_BASE 0x00A60000u
#define MBOX_OP 0u
#define MBOX_LEN 4u
#define MBOX_RESULT 8u
#define MBOX_ARG 12u
#define MBOX_NAME 16u
#define PATH_MAX_Q 48u
#define XFER_BASE 0x00A61000u
#define XFER_MAX 0x0009F000u
/* Print Screen: the block the game writes (LQuake/10cl025/sw/common/lquake_hw.h): magic, the picture's */
/* address, the palette (red, green, blue each); the picture's size; the wait for the game's next frame */
#define SHOT_BASE (MBOX_BASE + 0x400u)
#define SHOT_MAGIC 0x544F4853u
#define SHOT_FRAME 4u
#define SHOT_PAL 8u
#define PIC_W 320
#define PIC_H 240
#define PAL_ENTRIES 256u
#define RGB_RED 0
#define RGB_GREEN 1
#define RGB_BLUE 2
#define HOLD_WAIT_MS 120u
/* a file this large or larger gets its cluster chain as a list */
#define MAP_MIN 0x00100000u
/* requests */
#define OP_WRITE 2u
#define OP_READ_AT 3u
#define OP_DELETE 4u
#define OP_LIST 5u
/* results */
#define R_OK 0
#define R_ENOFILE (-1)
#define R_EIO (-2)
#define R_ETOOBIG (-3)
/* (inside this module: a folder of the path is missing) */
#define R_ENODIR (-4)
/* bytes of a word, bits of a byte */
#define WORD_BYTES 4u
#define BYTE_BITS 8u
#define BYTE_MASK 0xFFu
/* 8.3 names: base, extension */
#define BASE_LEN 8
#define EXT_LEN 3
#define DOT '.'
#define SLASH '/'
/* the game's folder in the card's root (the root's cluster for fat_list) */
#define ROOT_CLUS 0u
/* the console's requests (quake_console) for the loader's task */
#define ASK_NONE 0
#define ASK_MEM 1
#define ASK_TEXT 2
#define ASK_STAT 3
#define ASK_FILL 4
/* a memory dump: bytes per line; the most bytes one request shows; the text rows' widest line */
#define DUMP_LINE 16u
#define DUMP_MAX 0x10000u
#define TEXT_WIDTH_MAX 160u
/* a console line's buffer; the last request's text */
#define LINE_LEN 200
#define LAST_LEN 120
/* characters: the colour bit Quake II sets, the printable range, a space */
#define CHAR_MASK 0x7Fu
#define CHAR_FIRST 0x20u
#define CHAR_LAST 0x7Eu
#define SPACE ' '
/* hexadecimal: the base, digits of a byte / an address, a nibble */
#define HEX_BASE 16
#define DEC_BASE 10
#define HEX_BYTE_DIGITS 2u
#define HEX_ADDR_DIGITS 8u
#define NIBBLE_BITS 4u
#define NIBBLE_MASK 0xFu
static const char QUAKE_DIR11[FAT_NAME11_LEN + 1] = "QUAKE2     ";
/* the same folder as a long name (the scan compares both) */
static const char QUAKE_DIR_NAME[] = "QUAKE2";
/* the digits of hexadecimal numbers */
static const char HEX_DIGITS[] = "0123456789abcdef";
/* the requests' names for the trace */
static const char *const OP_NAMES[] = {"?", "?", "write", "read", "delete", "list"};

/* a search in a folder: by name (the long name, any case, or the 8.3 name; a folder or a file), or the */
/* n-th file */
typedef struct
{
    const char *pc_name11;
    const char *pc_comp;
    char ac_sname[FAT_NAME11_LEN];
    int32_t i32_dir;
    uint32_t ui32_index;
    uint32_t ui32_count;
    int32_t i32_found;
    uint32_t ui32_clus;
    uint32_t ui32_size;
    char ac_name[NAME_BUF_LEN];
} qfind_t;

/* the game's folder; the machine runs */
static uint32_t g_ui32_root = 0;
static int32_t g_i32_on = 0;
/* the file kept open: its path, the reader */
static char g_ac_open[PATH_MAX_Q + ONE];
static FFILE *g_ps_open = NULL;
/* the last request (for the console) */
static char g_ac_last[LAST_LEN];
/* the console's request (set by its task, done by the loader's), the trace on / off */
static volatile int32_t g_i32_ask = ASK_NONE;
static volatile uint32_t g_ui32_ask_addr = 0;
static volatile uint32_t g_ui32_ask_len = 0;
static volatile uint32_t g_ui32_ask_width = 0;
static volatile uint32_t g_ui32_ask_value = 0;
static volatile int32_t g_i32_trace = 0;
/* requests served, bytes read, the time since the last request (FPGA timer clocks, kept as whole ms) */
static uint32_t g_ui32_reqs = 0;
static uint32_t g_ui32_bytes = 0;
static uint32_t g_ui32_idle_ms = 0;
static uint32_t g_ui32_idle_clk = 0;
static uint32_t g_ui32_timer = 0;

/* two paths the same */
static int32_t same_path(const char *pc_a, const char *pc_b)
{
/* local variables */
    uint32_t ui32_index;
    int32_t i32_same;

/* start values */
    ui32_index = 0;
    i32_same = YES;
    while ((i32_same != 0) && (ui32_index < PATH_MAX_Q) && ((pc_a[ui32_index] != '\0') || (pc_b[ui32_index] != '\0')))
    {
        if (pc_a[ui32_index] != pc_b[ui32_index])
        {
            i32_same = 0;
        }
        ui32_index++;
    }
    return i32_same;
}

/* a word of the machine's memory (low byte first) */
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
/* byte by byte */
        ui32_value |= (uint32_t)cart_peek(ui32_addr + ui32_index) << (ui32_index * BYTE_BITS);
    }
    return ui32_value;
}

/* a word into the machine's memory */
static void poke32(uint32_t ui32_addr, uint32_t ui32_value)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = 0;
    for (ui32_index = 0; ui32_index < WORD_BYTES; ui32_index++)
    {
/* low byte first */
        cart_poke(ui32_addr + ui32_index, (uint8_t)((ui32_value >> (ui32_index * BYTE_BITS)) & BYTE_MASK));
    }
}

/* a name of the folder the same as a path component (any case) */
static int32_t same_name(const char *pc_name, const char *pc_comp)
{
/* local variables */
    int32_t i32_index;
    int32_t i32_a;
    int32_t i32_b;
    int32_t i32_same;

/* start values */
    i32_index = 0;
    i32_a = 0;
    i32_b = 0;
    i32_same = YES;
    while ((i32_same != 0) && ((pc_name[i32_index] != '\0') || ((pc_comp[i32_index] != '\0') && (pc_comp[i32_index] != SLASH))))
    {
/* upper case both */
        i32_a = pc_name[i32_index];
        i32_b = (pc_comp[i32_index] == SLASH) ? 0 : pc_comp[i32_index];
        i32_a = ((i32_a >= 'a') && (i32_a <= 'z')) ? (i32_a - 'a' + 'A') : i32_a;
        i32_b = ((i32_b >= 'a') && (i32_b <= 'z')) ? (i32_b - 'a' + 'A') : i32_b;
        if (i32_a != i32_b)
        {
            i32_same = 0;
        }
        i32_index++;
    }
    return i32_same;
}

/* the folder scan: the entry with the name (a folder or a file, as asked), or the n-th file */
static int32_t qfind_cb(const DIRENT *ps_entry, void *p_ctx)
{
/* local variables */
    qfind_t *ps_find;
    int32_t i32_stop;
    int32_t i32_is_dir;

/* start values */
    ps_find = (qfind_t *)p_ctx;
    i32_stop = 0;
    i32_is_dir = ((ps_entry->ui8_attr & ATTR_DIR) != 0) ? YES : 0;
/* by name */
    if ((ps_find->pc_name11 != NULL) && (i32_is_dir == ps_find->i32_dir) &&
        ((u_memcmp(ps_entry->ac_sname, ps_find->pc_name11, FAT_NAME11_LEN) == 0) || (same_name(ps_entry->ac_name, ps_find->pc_comp) != 0)))
    {
        u_memcpy(ps_find->ac_sname, ps_entry->ac_sname, FAT_NAME11_LEN);
        ps_find->ui32_clus = ps_entry->ui32_clus;
        ps_find->ui32_size = ps_entry->ui32_size;
        ps_find->i32_found = YES;
        i32_stop = YES;
    }
/* the n-th file (not "." or "..") */
    if ((ps_find->pc_name11 == NULL) && (i32_is_dir == 0) && (ps_entry->ac_sname[0] != DOT))
    {
        if (ps_find->ui32_count == ps_find->ui32_index)
        {
            u_strncpy(ps_find->ac_name, ps_entry->ac_name, NAME_BUF_LEN - YES);
            ps_find->i32_found = YES;
            i32_stop = YES;
        }
        ps_find->ui32_count++;
    }
/* non-zero stops the scan */
    return i32_stop;
}

/* the next path component (up to "/" or the end) as an 8.3 name; the position after it */
static int32_t next_name11(const char *pc_path, int32_t i32_pos, char ac_name11[FAT_NAME11_LEN])
{
/* local variables */
    int32_t i32_out;
    char c_char;

/* start values */
    i32_out = 0;
    c_char = '\0';
/* blanks first */
    u_memset(ac_name11, ' ', FAT_NAME11_LEN);
/* the base name */
    while ((pc_path[i32_pos] != '\0') && (pc_path[i32_pos] != SLASH) && (pc_path[i32_pos] != DOT))
    {
        c_char = pc_path[i32_pos];
        if (i32_out < BASE_LEN)
        {
/* upper case */
            ac_name11[i32_out] = ((c_char >= 'a') && (c_char <= 'z')) ? (char)(c_char - 'a' + 'A') : c_char;
        }
        i32_out++;
        i32_pos++;
    }
/* the extension */
    if (pc_path[i32_pos] == DOT)
    {
        i32_pos++;
    }
    i32_out = BASE_LEN;
    while ((pc_path[i32_pos] != '\0') && (pc_path[i32_pos] != SLASH))
    {
        c_char = pc_path[i32_pos];
        if (i32_out < (BASE_LEN + EXT_LEN))
        {
/* upper case */
            ac_name11[i32_out] = ((c_char >= 'a') && (c_char <= 'z')) ? (char)(c_char - 'a' + 'A') : c_char;
        }
        i32_out++;
        i32_pos++;
    }
    return i32_pos;
}

/* the folder of a path (all its components but the last, from the game's folder on) and the last */
/* component as an 8.3 name: R_OK, R_ENOFILE (a folder is missing), R_EIO */
static int32_t walk(const char *pc_path, int32_t i32_whole, uint32_t *pui32_dir, char ac_leaf11[FAT_NAME11_LEN],
                    const char **ppc_leaf)
{
/* local variables */
    qfind_t s_find;
    char ac_name11[FAT_NAME11_LEN];
    uint32_t ui32_dir;
    int32_t i32_pos;
    int32_t i32_comp;
    int32_t i32_result;

/* start values */
    u_memset(&s_find, 0, sizeof(s_find));
    ui32_dir = g_ui32_root;
    i32_pos = 0;
    i32_comp = 0;
    i32_result = R_OK;
    u_memset(ac_leaf11, ' ', FAT_NAME11_LEN);
    *ppc_leaf = pc_path;
/* component by component */
    while ((pc_path[i32_pos] != '\0') && (i32_result == R_OK))
    {
        i32_comp = i32_pos;
        i32_pos = next_name11(pc_path, i32_pos, ac_name11);
        if (pc_path[i32_pos] == SLASH)
        {
            i32_pos++;
        }
/* the last one is the leaf, unless the whole path is a folder */
        if ((pc_path[i32_pos] == '\0') && (i32_whole == 0))
        {
            u_memcpy(ac_leaf11, ac_name11, FAT_NAME11_LEN);
            *ppc_leaf = &pc_path[i32_comp];
        }
        else
        {
/* a folder: into it */
            u_memset(&s_find, 0, sizeof(s_find));
            s_find.pc_name11 = ac_name11;
            s_find.pc_comp = &pc_path[i32_comp];
            s_find.i32_dir = YES;
            if (fat_list(ui32_dir, qfind_cb, &s_find) != FAT_OK)
            {
                i32_result = R_EIO;
            }
            else if (s_find.i32_found == 0)
            {
                i32_result = R_ENOFILE;
            }
            else
            {
                ui32_dir = s_find.ui32_clus;
            }
        }
    }
    *pui32_dir = ui32_dir;
    return i32_result;
}

/* the file a path names: R_OK (s_find filled), R_ENOFILE (not in its folder), R_ENODIR, R_EIO; its folder */
static int32_t find_file(const char *pc_path, qfind_t *ps_find, uint32_t *pui32_dir, char ac_leaf11[FAT_NAME11_LEN])
{
/* local variables */
    const char *pc_leaf;
    int32_t i32_result;

/* start values */
    pc_leaf = pc_path;
    u_memset(ps_find, 0, sizeof(*ps_find));
    i32_result = walk(pc_path, 0, pui32_dir, ac_leaf11, &pc_leaf);
    if (i32_result == R_ENOFILE)
    {
        i32_result = R_ENODIR;
    }
    if (i32_result == R_OK)
    {
/* the file in its folder */
        ps_find->pc_name11 = ac_leaf11;
        ps_find->pc_comp = pc_leaf;
        ps_find->i32_dir = 0;
        if (fat_list(*pui32_dir, qfind_cb, ps_find) != FAT_OK)
        {
            i32_result = R_EIO;
        }
        else if (ps_find->i32_found == 0)
        {
            i32_result = R_ENOFILE;
        }
    }
    return i32_result;
}

/* a read at an offset: up to ui32_len bytes into the transfer buffer; the bytes read and the size back */
static int32_t serve_read_at(const char *pc_path, uint32_t ui32_off, uint32_t ui32_len)
{
/* local variables */
    qfind_t s_find;
    char ac_leaf11[FAT_NAME11_LEN];
    uint32_t ui32_dir;
    uint32_t ui32_got;
    int32_t i32_result;

/* start values */
    u_memset(&s_find, 0, sizeof(s_find));
    ui32_dir = 0;
    ui32_got = 0;
    i32_result = R_OK;
    if (ui32_len > XFER_MAX)
    {
        i32_result = R_ETOOBIG;
    }
/* the file kept open, or a new one */
    if ((i32_result == R_OK) && ((g_ps_open == NULL) || (same_path(g_ac_open, pc_path) == 0)))
    {
        if (g_ps_open == NULL)
        {
            g_ps_open = (FFILE *)malloc(sizeof(FFILE));
/* no list of a chain yet */
            if (g_ps_open != NULL)
            {
                u_memset(g_ps_open, 0, sizeof(FFILE));
            }
        }
        g_ac_open[0] = '\0';
        i32_result = (g_ps_open == NULL) ? R_EIO : find_file(pc_path, &s_find, &ui32_dir, ac_leaf11);
        if (i32_result == R_ENODIR)
        {
            i32_result = R_ENOFILE;
        }
        if (i32_result == R_OK)
        {
/* open: kept for the next reads; a large file's chain as a list (a pak is read all over: each seek */
/* backwards would walk its chain from the start) */
            ff_unmap(g_ps_open);
            ff_open(g_ps_open, s_find.ui32_clus, s_find.ui32_size);
            if (s_find.ui32_size >= MAP_MIN)
            {
                (void)ff_map(g_ps_open);
            }
            u_strncpy(g_ac_open, pc_path, PATH_MAX_Q);
        }
    }
/* the bytes from the offset on */
    if (i32_result == R_OK)
    {
        ui32_got = (ui32_off < g_ps_open->ui32_size) ? (g_ps_open->ui32_size - ui32_off) : 0;
        if (ui32_got > ui32_len)
        {
            ui32_got = ui32_len;
        }
        ff_seek(g_ps_open, ui32_off);
        if ((ui32_got != 0) && (cart_load(g_ps_open, XFER_BASE, ui32_got) != FAT_OK))
        {
            i32_result = R_EIO;
            g_ac_open[0] = '\0';
        }
        poke32(MBOX_BASE + MBOX_LEN, ui32_got);
        poke32(MBOX_BASE + MBOX_ARG, g_ps_open->ui32_size);
    }
    return i32_result;
}

/* a write: the transfer buffer's bytes into a new file (an old one of the name goes first) */
static int32_t serve_write(const char *pc_path, uint32_t ui32_len)
{
/* local variables */
    FWFILE *ps_file;
    qfind_t s_find;
    char ac_leaf11[FAT_NAME11_LEN];
    uint32_t ui32_dir;
    uint32_t ui32_index;
    int32_t i32_result;

/* start values */
    ps_file = (FWFILE *)malloc(sizeof(FWFILE));
    u_memset(&s_find, 0, sizeof(s_find));
    ui32_dir = 0;
    ui32_index = 0;
    i32_result = R_EIO;
/* the file read last may be this one */
    g_ac_open[0] = '\0';
    if ((ps_file != NULL) && (ui32_len <= XFER_MAX))
    {
        i32_result = find_file(pc_path, &s_find, &ui32_dir, ac_leaf11);
    }
/* an old file of the name goes first (by its own 8.3 name) */
    if ((i32_result == R_OK) && (fat_delete(ui32_dir, s_find.ac_sname) != FAT_OK))
    {
        i32_result = R_EIO;
    }
    else if (i32_result == R_ENOFILE)
    {
        i32_result = R_OK;
    }
/* the new one in, byte by byte */
    if ((i32_result == R_OK) && (fw_create(ps_file, ui32_dir, ac_leaf11) == FAT_OK))
    {
        for (ui32_index = 0; (ui32_index < ui32_len) && (i32_result == R_OK); ui32_index++)
        {
            if (fw_putc(ps_file, cart_peek(XFER_BASE + ui32_index)) != FAT_OK)
            {
                i32_result = R_EIO;
            }
        }
/* closed: its directory entry */
        if (i32_result == R_OK)
        {
            i32_result = (fw_close(ps_file) == FAT_OK) ? R_OK : R_EIO;
        }
        else
        {
            fw_discard(ps_file);
        }
    }
    else if (i32_result == R_OK)
    {
        i32_result = R_EIO;
    }
/* the buffer back */
    if (ps_file != NULL)
    {
        free(ps_file);
    }
    return i32_result;
}

/* a delete */
static int32_t serve_delete(const char *pc_path)
{
/* local variables */
    qfind_t s_find;
    char ac_leaf11[FAT_NAME11_LEN];
    uint32_t ui32_dir;
    int32_t i32_result;

/* start values */
    ui32_dir = 0;
    g_ac_open[0] = '\0';
    i32_result = find_file(pc_path, &s_find, &ui32_dir, ac_leaf11);
    if (i32_result == R_ENODIR)
    {
        i32_result = R_ENOFILE;
    }
    if (i32_result == R_OK)
    {
/* by its own 8.3 name */
        i32_result = (fat_delete(ui32_dir, s_find.ac_sname) == FAT_OK) ? R_OK : R_EIO;
    }
    return i32_result;
}

/* the folder's n-th file name (lower case) into the transfer buffer */
static int32_t serve_list(const char *pc_path, uint32_t ui32_n)
{
/* local variables */
    qfind_t s_find;
    char ac_leaf11[FAT_NAME11_LEN];
    const char *pc_leaf;
    uint32_t ui32_dir;
    uint32_t ui32_index;
    int32_t i32_char;
    int32_t i32_result;

/* start values */
    u_memset(&s_find, 0, sizeof(s_find));
    pc_leaf = pc_path;
    ui32_dir = 0;
    ui32_index = 0;
    i32_char = 0;
    i32_result = walk(pc_path, YES, &ui32_dir, ac_leaf11, &pc_leaf);
    if (i32_result == R_OK)
    {
/* the n-th file */
        s_find.ui32_index = ui32_n;
        if (fat_list(ui32_dir, qfind_cb, &s_find) != FAT_OK)
        {
            i32_result = R_EIO;
        }
        else if (s_find.i32_found == 0)
        {
            i32_result = R_ENOFILE;
        }
    }
    if (i32_result == R_OK)
    {
/* its name, lower case, with its terminator */
        for (ui32_index = 0; ui32_index < NAME_BUF_LEN; ui32_index++)
        {
            i32_char = s_find.ac_name[ui32_index];
            cart_poke(XFER_BASE + ui32_index, (uint8_t)(((i32_char >= 'A') && (i32_char <= 'Z')) ? (i32_char - 'A' + 'a') : i32_char));
        }
    }
    return i32_result;
}

/* find the game's folder and start the game */
int32_t quake_start(void)
{
/* local variables */
    qfind_t s_find;
    int32_t i32_result;

/* start values */
    u_memset(&s_find, 0, sizeof(s_find));
    s_find.pc_name11 = QUAKE_DIR11;
/* the long-name comparison needs its text too (NULL crashed on the card's first folder) */
    s_find.pc_comp = QUAKE_DIR_NAME;
    s_find.i32_dir = YES;
    i32_result = FAT_EIO;
    if (fat_list(ROOT_CLUS, qfind_cb, &s_find) == FAT_OK)
    {
        i32_result = (s_find.i32_found != 0) ? QUAKE_OK : QUAKE_ENODIR;
    }
/* the mailbox empty, the CPU runs */
    if (i32_result == QUAKE_OK)
    {
        g_ui32_root = s_find.ui32_clus;
        g_ac_open[0] = '\0';
/* the console's counts from zero */
        g_ac_last[0] = '\0';
        g_ui32_reqs = 0;
        g_ui32_bytes = 0;
        g_ui32_idle_ms = 0;
        g_ui32_idle_clk = 0;
        g_ui32_timer = TIMER;
        MCLR = ST_MBOX;
        MCTL = MC_RUN;
        cart_begin(MC_PAGE_LSB, MC_RUN);
        g_i32_on = YES;
    }
    return i32_result;
}

/* a number in hexadecimal, ui32_digits digits, at pc_dst: the end */
static char *hex_put(char *pc_dst, uint32_t ui32_value, uint32_t ui32_digits)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = 0;
    for (ui32_index = 0; ui32_index < ui32_digits; ui32_index++)
    {
/* the highest digit first */
        pc_dst[ui32_index] = HEX_DIGITS[(ui32_value >> ((ui32_digits - ONE - ui32_index) * NIBBLE_BITS)) & NIBBLE_MASK];
    }
    pc_dst[ui32_digits] = '\0';
    return pc_dst + ui32_digits;
}

/* the console's "quake mem": the machine's memory in hexadecimal and as characters, 16 bytes a line */
static void dump_mem(uint32_t ui32_addr, uint32_t ui32_len)
{
/* local variables */
    char ac_line[LINE_LEN];
    char *pc_end;
    uint32_t ui32_pos;
    uint32_t ui32_index;
    uint32_t ui32_char;
    uint8_t aui8_bytes[DUMP_LINE];

/* start values */
    pc_end = ac_line;
    ui32_pos = 0;
    ui32_index = 0;
    ui32_char = 0;
    for (ui32_pos = 0; ui32_pos < ui32_len; ui32_pos += DUMP_LINE)
    {
/* the address, then the bytes in hexadecimal */
        pc_end = hex_put(ac_line, ui32_addr + ui32_pos, HEX_ADDR_DIGITS);
        for (ui32_index = 0; ui32_index < DUMP_LINE; ui32_index++)
        {
            aui8_bytes[ui32_index] = cart_peek(ui32_addr + ui32_pos + ui32_index);
            *pc_end = SPACE;
            pc_end = hex_put(pc_end + ONE, aui8_bytes[ui32_index], HEX_BYTE_DIGITS);
        }
/* the same as characters */
        *pc_end = SPACE;
        pc_end++;
        for (ui32_index = 0; ui32_index < DUMP_LINE; ui32_index++)
        {
            ui32_char = aui8_bytes[ui32_index];
            *pc_end = ((ui32_char >= CHAR_FIRST) && (ui32_char <= CHAR_LAST)) ? (char)ui32_char : DOT;
            pc_end++;
        }
        *pc_end = '\0';
        log_line(ac_line);
    }
}

/* the console's "quake fill": ui32_len bytes of a value from ui32_addr on (a value above 0xFF: each byte is */
/* its address's low byte, a pattern that shows where bytes went) */
static void fill_mem(uint32_t ui32_addr, uint32_t ui32_len, uint32_t ui32_value)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = 0;
    for (ui32_index = 0; ui32_index < ui32_len; ui32_index++)
    {
/* the value, or the address's low byte */
        cart_poke(ui32_addr + ui32_index, (uint8_t)((ui32_value > BYTE_MASK) ? ((ui32_addr + ui32_index) & BYTE_MASK) : ui32_value));
    }
/* the last bytes out of the link's buffer: a read does it */
    (void)cart_peek(ui32_addr);
    log_line("LQuake: filled");
}

/* the console's "quake text": the memory as rows of characters (Quake II's console buffer: its colour bit */
/* off), rows of spaces left out */
static void dump_text(uint32_t ui32_addr, uint32_t ui32_len, uint32_t ui32_width)
{
/* local variables */
    char ac_line[LINE_LEN];
    char *pc_end;
    uint32_t ui32_pos;
    uint32_t ui32_index;
    uint32_t ui32_char;
    uint32_t ui32_used;

/* start values */
    pc_end = ac_line;
    ui32_pos = 0;
    ui32_index = 0;
    ui32_char = 0;
    ui32_used = 0;
    for (ui32_pos = 0; (ui32_pos + ui32_width) <= ui32_len; ui32_pos += ui32_width)
    {
/* the row's number, its characters */
        pc_end = hex_put(ac_line, ui32_pos / ui32_width, HEX_ADDR_DIGITS / HEX_BYTE_DIGITS);
        *pc_end = SPACE;
        pc_end++;
        ui32_used = 0;
        for (ui32_index = 0; ui32_index < ui32_width; ui32_index++)
        {
            ui32_char = cart_peek(ui32_addr + ui32_pos + ui32_index) & CHAR_MASK;
            ui32_char = ((ui32_char >= CHAR_FIRST) && (ui32_char <= CHAR_LAST)) ? ui32_char : (uint32_t)SPACE;
            pc_end[ui32_index] = (char)ui32_char;
/* the row's last character that is not a space */
            if (ui32_char != (uint32_t)SPACE)
            {
                ui32_used = ui32_index + ONE;
            }
        }
        pc_end[ui32_used] = '\0';
/* only rows with text */
        if (ui32_used != 0)
        {
            log_line(ac_line);
        }
    }
}

/* the console's "quake": the requests served, the time since the last one, the last one */
static void log_stat(void)
{
/* local variables */
    char ac_line[LINE_LEN];
    char *pc_end;

/* start values */
    pc_end = u_strcpy(ac_line, "LQuake: ");
    pc_end = u_strcpy(pc_end, (g_i32_on != 0) ? "on, " : "off, ");
    pc_end = u_utoa(pc_end, g_ui32_reqs);
    pc_end = u_strcpy(pc_end, " requests, ");
    pc_end = u_utoa(pc_end, g_ui32_bytes);
    pc_end = u_strcpy(pc_end, " bytes read, the last ");
    pc_end = u_utoa(pc_end, g_ui32_idle_ms);
    pc_end = u_strcpy(pc_end, " ms ago: ");
    u_strncpy(pc_end, g_ac_last, LAST_LEN - ONE);
    log_line(ac_line);
}

/* the last request as text: what, the file, offset / index, length, the answer */
static void note_request(uint32_t ui32_op, const char *pc_path, uint32_t ui32_arg, uint32_t ui32_len, int32_t i32_result)
{
/* local variables */
    char *pc_end;

/* start values */
    pc_end = u_strcpy(g_ac_last, (ui32_op <= OP_LIST) ? OP_NAMES[ui32_op] : "?");
    *pc_end = SPACE;
    pc_end = u_strncpy(pc_end + ONE, pc_path, PATH_MAX_Q);
    pc_end = u_strcpy(pc_end, " @");
    pc_end = u_utoa(pc_end, ui32_arg);
    pc_end = u_strcpy(pc_end, " len ");
    pc_end = u_utoa(pc_end, ui32_len);
    pc_end = u_strcpy(pc_end, " -> ");
    if (i32_result < 0)
    {
        *pc_end = '-';
        pc_end++;
        i32_result = -i32_result;
    }
    u_utoa(pc_end, (uint32_t)i32_result);
}

/* the console's "quake [trace on|off | mem ADDR LEN | text ADDR LEN WIDTH | fill ADDR LEN VALUE]" (the console's task: the loader's */
/* task does the work in quake_service) */
void quake_console(const char *pc_arg)
{
/* local variables */
    char *pc_next;
    uint32_t ui32_addr;
    uint32_t ui32_len;
    uint32_t ui32_width;

/* start values */
    pc_next = NULL;
    ui32_addr = 0;
    ui32_len = 0;
    ui32_width = 0;
    if ((pc_arg != NULL) && (u_stricmp(pc_arg, "trace on") == 0))
    {
        g_i32_trace = YES;
    }
    else if ((pc_arg != NULL) && (u_stricmp(pc_arg, "trace off") == 0))
    {
        g_i32_trace = 0;
    }
/* a dump: the address, the length (hexadecimal), for text the row's width (decimal) */
/* a fill: the address, the length, the value (hexadecimal) */
    else if ((pc_arg != NULL) && (pc_arg[0] == 'f'))
    {
        ui32_addr = (uint32_t)strtoul(pc_arg + u_strlen("fill"), &pc_next, HEX_BASE);
        ui32_len = (uint32_t)strtoul(pc_next, &pc_next, HEX_BASE);
        g_ui32_ask_value = (uint32_t)strtoul(pc_next, &pc_next, HEX_BASE);
        g_ui32_ask_addr = ui32_addr;
        g_ui32_ask_len = (ui32_len > DUMP_MAX) ? DUMP_MAX : ui32_len;
        g_i32_ask = ASK_FILL;
    }
    else if ((pc_arg != NULL) && ((pc_arg[0] == 'm') || (pc_arg[0] == 't')))
    {
        ui32_addr = (uint32_t)strtoul(pc_arg + ONE + u_strlen((pc_arg[0] == 'm') ? "em" : "ext"), &pc_next, HEX_BASE);
        ui32_len = (uint32_t)strtoul(pc_next, &pc_next, HEX_BASE);
        ui32_width = (uint32_t)strtoul(pc_next, &pc_next, DEC_BASE);
        if (ui32_len > DUMP_MAX)
        {
            ui32_len = DUMP_MAX;
        }
        if ((ui32_width == 0) || (ui32_width > TEXT_WIDTH_MAX))
        {
            ui32_width = TEXT_WIDTH_MAX;
        }
        g_ui32_ask_addr = ui32_addr;
        g_ui32_ask_len = ui32_len;
        g_ui32_ask_width = ui32_width;
        g_i32_ask = (pc_arg[0] == 'm') ? ASK_MEM : ASK_TEXT;
    }
    else
    {
/* the state */
    }
/* the state always (after a dump's lines) */
    if (g_i32_ask == ASK_NONE)
    {
        g_i32_ask = ASK_STAT;
    }
}

/* main loop: the game's file requests */
void quake_service(void)
{
/* local variables */
    char ac_path[PATH_MAX_Q + ONE];
    uint32_t ui32_op;
    uint32_t ui32_len;
    uint32_t ui32_arg;
    uint32_t ui32_index;
    uint32_t ui32_now;
    int32_t i32_result;

/* start values */
    ui32_op = 0;
    ui32_len = 0;
    ui32_arg = 0;
    ui32_index = 0;
    i32_result = R_EIO;
    ui32_now = 0;
/* the time since the last request */
    if (g_i32_on != 0)
    {
        ui32_now = TIMER;
        g_ui32_idle_clk += ui32_now - g_ui32_timer;
        g_ui32_timer = ui32_now;
        g_ui32_idle_ms += g_ui32_idle_clk / CLK_PER_MS;
        g_ui32_idle_clk %= CLK_PER_MS;
    }
/* the console's request: fresh bytes (writing MCTL again clears the link's read cache) */
    if ((g_i32_ask == ASK_MEM) || (g_i32_ask == ASK_TEXT) || (g_i32_ask == ASK_FILL))
    {
        cart_begin(MC_PAGE_LSB, MC_RUN);
    }
/* a test: bytes of one value written (the address counts into the low byte when the value is above 0xFF) */
    if (g_i32_ask == ASK_FILL)
    {
        fill_mem(g_ui32_ask_addr, g_ui32_ask_len, g_ui32_ask_value);
    }
    if (g_i32_ask == ASK_MEM)
    {
        dump_mem(g_ui32_ask_addr, g_ui32_ask_len);
    }
    else if (g_i32_ask == ASK_TEXT)
    {
        dump_text(g_ui32_ask_addr, g_ui32_ask_len, g_ui32_ask_width);
    }
    else if (g_i32_ask == ASK_STAT)
    {
        log_stat();
    }
    g_i32_ask = ASK_NONE;
    if ((g_i32_on != 0) && ((MCTL & ST_MBOX) != 0))
    {
/* the request: what, how much, where, which file */
        ui32_op = peek32(MBOX_BASE + MBOX_OP);
        ui32_len = peek32(MBOX_BASE + MBOX_LEN);
        ui32_arg = peek32(MBOX_BASE + MBOX_ARG);
        for (ui32_index = 0; ui32_index < PATH_MAX_Q; ui32_index++)
        {
            ac_path[ui32_index] = (char)cart_peek(MBOX_BASE + MBOX_NAME + ui32_index);
        }
        ac_path[PATH_MAX_Q] = '\0';
/* the request */
        if (ui32_op == OP_READ_AT)
        {
            i32_result = serve_read_at(ac_path, ui32_arg, ui32_len);
        }
        else if (ui32_op == OP_WRITE)
        {
            i32_result = serve_write(ac_path, ui32_len);
        }
        else if (ui32_op == OP_DELETE)
        {
            i32_result = serve_delete(ac_path);
        }
        else if (ui32_op == OP_LIST)
        {
            i32_result = serve_list(ac_path, ui32_arg);
        }
/* the answer, then the request is done */
        poke32(MBOX_BASE + MBOX_RESULT, (uint32_t)i32_result);
        MCLR = ST_MBOX;
/* for the console: counted, the last one, each one while the trace is on */
        g_ui32_reqs++;
        if ((ui32_op == OP_READ_AT) && (i32_result == R_OK))
        {
            g_ui32_bytes += peek32(MBOX_BASE + MBOX_LEN);
        }
        note_request(ui32_op, ac_path, ui32_arg, ui32_len, i32_result);
        if (g_i32_trace != 0)
        {
            log_line(g_ac_last);
        }
        g_ui32_idle_ms = 0;
        g_ui32_idle_clk = 0;
    }
}

/* the card's folder QUAKE2 */
uint32_t quake_folder(void)
{
/* local variables */
    uint32_t ui32_dir;

/* start values */
    ui32_dir = g_ui32_root;
    return ui32_dir;
}

/* Print Screen: the game held, the picture shown and its palette as a BMP */
int32_t quake_screenshot(uint32_t ui32_dir, const char ac_name11[FAT_NAME11_LEN])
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
/* the game stops before its next frame; the picture on the screen stays (fresh reads: MCTL written) */
        cart_begin(MC_PAGE_LSB, MC_RUN | MC_HOLD);
        MCTL = MC_RUN | MC_HOLD;
        ui32_until = TIMER + (HOLD_WAIT_MS * CLK_PER_MS);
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
/* a row of the picture */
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
        cart_begin(MC_PAGE_LSB, MC_RUN);
        MCTL = MC_RUN;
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
    return i32_result;
}

/* back to the state after a start */
void quake_reset(void)
{
    g_i32_on = 0;
    g_ac_open[0] = '\0';
/* the list of the file kept open freed */
    if (g_ps_open != NULL)
    {
        ff_unmap(g_ps_open);
    }
}
