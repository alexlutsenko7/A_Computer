/* doom_test.cpp -- PC test of LDoom's ESP32 side (doom.cpp, with cart.cpp, compiled as C++) */
/* */
/* The FPGA is a small model: the memory commands of the snapshot port with the page field */
/* MCTL[6:0] (256 KB pages), a 32 MB memory, the mailbox bit (MSTAT / MCLR bit 0), the timer. */
/* The card is a FAT image made by the run script from the files of the tree folder: */
/* BIG.WAD (an IWAD of 4.5 MB: larger than the browser's size field), BAD.WAD (not a WAD), */
/* LDOOM.CFG (settings). Checks: */
/*   - BIG.WAD into the memory at WAD_BASE, its description, MCTL = run + WAD; BAD.WAD refused */
/*   - the mailbox: a whole file read, its first bytes only (and its size), a missing file, a */
/*     file written (new and over an old one) and read back from the card */
/*   - Print Screen: the picture and palette the game left are a 320 x 200 BMP on the card */
/* Usage: doom_test card.img tree */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* the registers and the platform */
#include "../../../ESP32/v2/src/hw.h"
#include "../../../ESP32/v2/src/hal.h"
/* the code under test */
#include "../../../ESP32/v2/src/fat.h"
#include "../../../ESP32/v2/src/doom.h"

/* hw.h: main is the ESP32 loader task */
#undef main

/* bytes of one card sector */
#define SECTOR_SIZE 512
/* results of the card functions */
#define SD_OK 0
#define SD_ERROR (-1)
/* what fifo_free always answers */
#define FIFO_ROOM 512
/* yes, one */
#define YES 1
#define ONE 1
/* the modelled memory: 32 MB */
#define MEM_LEN 0x2000000u
#define MEM_MASK 0x1FFFFFFu
/* registers (rtl/tape_loader.v) */
#define R_TIMER 0x18
#define R_SNAPDAT 0x34
#define R_SNAPCMD 0x30
#define R_MCTL 0x48
#define R_MCLR 0x4C
/* memory commands */
#define CMD_SHIFT 28
#define C_MRD 1u
#define C_MWR 2u
/* a page: 256 KB, its field MCTL[6:0] */
#define PAGE_SHIFT 18
#define PAGE_ADDR_MASK 0x3FFFFu
#define PAGE_MASK 0x7Fu
/* the timer: one millisecond per read (the FPGA's clock: 56 MHz) */
#define TIMER_STEP 56000u
/* the machine's layout (LDoom/10cl025/sw/common/ldoom_hw.h) */
#define WAD_BASE 0x00C00000u
#define WADINFO 0x00BFF000u
#define MBOX 0x00A60000u
#define XFER 0x00A61000u
#define SHOT 0x00A60400u
#define FB1 0x00A50000u
#define MC_RUN 0x80000000u
#define MC_WAD 0x40000000u
/* mailbox fields and requests */
#define M_OP 0u
#define M_LEN 4u
#define M_RESULT 8u
#define M_SIZE 12u
#define M_NAME 16u
#define OP_READ 1u
#define OP_WRITE 2u
/* the test files' sizes */
#define BIG_LEN 4718592u
#define CFG_LEN 200u
#define SAVE_LEN 100000u
#define SAVE2_LEN 5000u
#define PART_LEN 24u
/* the picture: its size, the BMP's size (header + palette + pixels) */
#define SHOT_W 320u
#define SHOT_H 200u
#define BMP_LEN (54u + 1024u + 64000u)
/* buffers */
#define FILE_MAX 0x500000u
#define PATH_LEN 300
/* the command line: the tree's folder */
#define ARG_TREE 2
/* the pattern's factor */
#define MIX 31u

/* the modelled memory, a file of the tree */
static uint8_t *g_pui8_mem;
static uint8_t *g_pui8_file;
/* the card, the tree */
static FILE *g_ps_card;
static const char *g_pc_tree;
/* the registers */
static uint32_t g_ui32_mctl;
static uint32_t g_ui32_dat;
static uint32_t g_ui32_mbox;
static uint32_t g_ui32_timer;
/* errors */
static int32_t g_i32_errors;
/* the name looked for, what was found */
static char g_ac_want[NAME_BUF_LEN];
static DIRENT g_s_found;
static int32_t g_i32_found;

/* a card sector read */
int32_t sd_read(uint32_t ui32_lba, uint8_t *pui8_buf)
{
    int32_t i32_result;

    i32_result = SD_ERROR;
/* seek, then read */
    if ((fseek(g_ps_card, (long)ui32_lba * SECTOR_SIZE, SEEK_SET) == 0) && (fread(pui8_buf, SECTOR_SIZE, ONE, g_ps_card) == ONE))
    {
        i32_result = SD_OK;
    }
    return i32_result;
}

/* a card sector written */
int32_t sd_write(uint32_t ui32_lba, const uint8_t *pui8_buf)
{
    int32_t i32_result;

    i32_result = SD_ERROR;
/* seek, then write */
    if ((fseek(g_ps_card, (long)ui32_lba * SECTOR_SIZE, SEEK_SET) == 0) && (fwrite(pui8_buf, SECTOR_SIZE, ONE, g_ps_card) == ONE))
    {
        i32_result = SD_OK;
    }
    return i32_result;
}

/* the pulse FIFO: always room */
uint32_t fifo_free(void)
{
    return FIFO_ROOM;
}

/* a command is dropped */
void fifo_push(uint32_t ui32_cmd)
{
    (void)ui32_cmd;
}

/* the FPGA answers */
int32_t link_alive(void)
{
    return YES;
}

/* a register read */
uint32_t hw_rd(uint8_t ui8_reg)
{
    uint32_t ui32_value;

    ui32_value = 0;
/* the data, MSTAT (the mailbox bit), the timer */
    if (ui8_reg == R_SNAPDAT)
    {
        ui32_value = g_ui32_dat;
    }
    else if (ui8_reg == R_MCTL)
    {
        ui32_value = g_ui32_mbox;
    }
    else if (ui8_reg == R_TIMER)
    {
        g_ui32_timer += TIMER_STEP;
        ui32_value = g_ui32_timer;
    }
    return ui32_value;
}

/* a register written */
void hw_wr(uint8_t ui8_reg, uint32_t ui32_value)
{
    uint32_t ui32_addr;

    ui32_addr = 0;
    if (ui8_reg == R_SNAPDAT)
    {
        g_ui32_dat = ui32_value;
    }
    else if (ui8_reg == R_MCTL)
    {
        g_ui32_mctl = ui32_value;
    }
    else if ((ui8_reg == R_MCLR) && ((ui32_value & ONE) != 0))
    {
        g_ui32_mbox = 0;
    }
/* a memory command: the page from MCTL */
    else if (ui8_reg == R_SNAPCMD)
    {
        ui32_addr = (((g_ui32_mctl & PAGE_MASK) << PAGE_SHIFT) | (ui32_value & PAGE_ADDR_MASK)) & MEM_MASK;
        if ((ui32_value >> CMD_SHIFT) == C_MRD)
        {
            g_ui32_dat = g_pui8_mem[ui32_addr];
        }
        if ((ui32_value >> CMD_SHIFT) == C_MWR)
        {
            g_pui8_mem[ui32_addr] = (uint8_t)g_ui32_dat;
        }
    }
}

/* bytes into the memory as whole link frames (esp_hw.cpp): here one memory command per byte of the model */
void mem_write(uint32_t ui32_addr, const uint8_t *pui8_data, uint32_t ui32_count)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = 0;
    for (ui32_index = 0; ui32_index < ui32_count; ui32_index++)
    {
/* the byte, then the write command */
        hw_wr(R_SNAPDAT, pui8_data[ui32_index]);
        hw_wr(R_SNAPCMD, (C_MWR << CMD_SHIFT) | (ui32_addr + ui32_index));
    }
}

/* a console line (esp_hw.cpp): shown */
void log_line(const char *pc_text)
{
    printf("  %s\n", pc_text);
}

/* a check: said when it fails */
static void check(bool b_ok, const char *pc_what)
{
    if (!b_ok)
    {
        printf("  ERROR: %s\n", pc_what);
        g_i32_errors++;
    }
}

/* a little-endian word of the memory */
static uint32_t mem32(uint32_t ui32_addr)
{
    uint32_t ui32_value;

    memcpy(&ui32_value, &g_pui8_mem[ui32_addr], sizeof(ui32_value));
    return ui32_value;
}

/* a word into the memory */
static void set32(uint32_t ui32_addr, uint32_t ui32_value)
{
    memcpy(&g_pui8_mem[ui32_addr], &ui32_value, sizeof(ui32_value));
}

/* directory scan: the entry of the wanted name */
static int32_t find_cb(const DIRENT *ps_entry, void *p_ctx)
{
    int32_t i32_stop;

    i32_stop = 0;
    (void)p_ctx;
/* kept for the caller */
    if (strcmp(ps_entry->ac_name, g_ac_want) == 0)
    {
        memcpy(&g_s_found, ps_entry, sizeof g_s_found);
        g_i32_found = YES;
        i32_stop = YES;
    }
    return i32_stop;
}

/* a file of the card's root folder */
static bool find(const char *pc_name)
{
    strncpy(g_ac_want, pc_name, NAME_MAX);
    g_i32_found = 0;
/* the scan */
    fat_list(0, find_cb, NULL);
    return g_i32_found != 0;
}

/* a file of the card read into g_pui8_file: its length (0: none) */
static uint32_t card_file(const char *pc_name)
{
    FFILE s_file;
    uint32_t ui32_index;
    uint32_t ui32_len;
    int32_t i32_char;

    ui32_len = 0;
    i32_char = 0;
/* found: read whole */
    if (find(pc_name))
    {
        ff_open(&s_file, g_s_found.ui32_clus, g_s_found.ui32_size);
        for (ui32_index = 0; (ui32_index < g_s_found.ui32_size) && (i32_char >= 0); ui32_index++)
        {
            i32_char = ff_getc(&s_file);
            g_pui8_file[ui32_index] = (uint8_t)i32_char;
        }
        ui32_len = g_s_found.ui32_size;
    }
    return ui32_len;
}

/* a file of the tree into g_pui8_file: its length */
static uint32_t tree_file(const char *pc_name)
{
    char ac_path[PATH_LEN];
    FILE *ps_file;
    uint32_t ui32_len;

    ui32_len = 0;
    snprintf(ac_path, sizeof ac_path, "%s/%s", g_pc_tree, pc_name);
    ps_file = fopen(ac_path, "rb");
/* read whole */
    if (ps_file != NULL)
    {
        ui32_len = (uint32_t)fread(g_pui8_file, ONE, FILE_MAX, ps_file);
        fclose(ps_file);
    }
    return ui32_len;
}

/* a mailbox request as the game makes it, answered by doom_service */
static int32_t request(uint32_t ui32_op, const char *pc_name, uint32_t ui32_len)
{
    memset(&g_pui8_mem[MBOX + M_NAME], 0, NAME_BUF_LEN / 2);
    strcpy((char *)&g_pui8_mem[MBOX + M_NAME], pc_name);
    set32(MBOX + M_OP, ui32_op);
    set32(MBOX + M_LEN, ui32_len);
    set32(MBOX + M_RESULT, 0xEEEEEEEEu);
    g_ui32_mbox = ONE;
/* the main loop's call */
    doom_service();
    check(g_ui32_mbox == 0, "the request was not cleared");
    return (int32_t)mem32(MBOX + M_RESULT);
}

/* the WAD, the mailbox, the screenshot */
int main(int argc, char **argv)
{
    uint32_t ui32_index;
    uint32_t ui32_len;
    uint32_t ui32_clus;
    int32_t i32_result;

    g_i32_errors = 0;
    ui32_len = 0;
    ui32_clus = 0;
    if (argc <= ARG_TREE)
    {
        printf("doom_test card.img tree\n");
        return ONE;
    }
    g_pc_tree = argv[ARG_TREE];
    g_ps_card = fopen(argv[1], "r+b");
    g_pui8_mem = (uint8_t *)calloc(MEM_LEN, ONE);
    g_pui8_file = (uint8_t *)malloc(FILE_MAX);
    check(fat_mount() == FAT_OK, "card not mounted");
/* BAD.WAD is refused */
    check(find("BAD.WAD"), "BAD.WAD not on the card");
    check(doom_load(0, g_s_found.ui32_clus, "BAD.WAD", NULL) == DOOM_EBAD, "BAD.WAD not refused");
/* BIG.WAD: in the memory as on the card, described, the CPU runs */
    check(find("BIG.WAD"), "BIG.WAD not on the card");
    ui32_clus = g_s_found.ui32_clus;
    i32_result = doom_load(0, ui32_clus, "BIG.WAD", NULL);
    check(i32_result == DOOM_OK, "BIG.WAD not loaded");
    ui32_len = tree_file("BIG.WAD");
    check(ui32_len == BIG_LEN, "BIG.WAD of the tree");
    check(memcmp(&g_pui8_mem[WAD_BASE], g_pui8_file, ui32_len) == 0, "the WAD in the memory differs");
    check(mem32(WADINFO) == 0x49444157u, "WAD magic");
    check(mem32(WADINFO + 4u) == BIG_LEN, "WAD length");
    check(strcmp((char *)&g_pui8_mem[WADINFO + 8u], "BIG.WAD") == 0, "WAD name");
    check((g_ui32_mctl & (MC_RUN | MC_WAD)) == (MC_RUN | MC_WAD), "MCTL not run + WAD");
    printf("  BIG.WAD: %u bytes loaded, BAD.WAD refused\n", (unsigned)ui32_len);
/* the settings: whole, then the first bytes only */
    check(request(OP_READ, "LDOOM.CFG", 0) == 0, "LDOOM.CFG not read");
    ui32_len = tree_file("LDOOM.CFG");
    check((mem32(MBOX + M_LEN) == CFG_LEN) && (mem32(MBOX + M_SIZE) == CFG_LEN), "LDOOM.CFG length");
    check(memcmp(&g_pui8_mem[XFER], g_pui8_file, CFG_LEN) == 0, "LDOOM.CFG contents");
    memset(&g_pui8_mem[XFER], 0, CFG_LEN);
    check(request(OP_READ, "LDOOM.CFG", PART_LEN) == 0, "LDOOM.CFG part not read");
    check((mem32(MBOX + M_LEN) == PART_LEN) && (mem32(MBOX + M_SIZE) == CFG_LEN), "part length / size");
    check((memcmp(&g_pui8_mem[XFER], g_pui8_file, PART_LEN) == 0) && (g_pui8_mem[XFER + PART_LEN] == 0), "part contents");
    check(request(OP_READ, "NOFILE.CFG", 0) == -1, "a missing file not reported");
    printf("  mailbox reads: whole, part, missing\n");
/* a saved game written, written again shorter, read back */
    for (ui32_index = 0; ui32_index < SAVE_LEN; ui32_index++)
    {
        g_pui8_mem[XFER + ui32_index] = (uint8_t)(ui32_index * MIX);
    }
    check(request(OP_WRITE, "D1SAV0.DSG", SAVE_LEN) == 0, "D1SAV0.DSG not written");
    ui32_len = card_file("D1SAV0.DSG");
    check(ui32_len == SAVE_LEN, "D1SAV0.DSG length");
    check(memcmp(g_pui8_file, &g_pui8_mem[XFER], SAVE_LEN) == 0, "D1SAV0.DSG contents");
    for (ui32_index = 0; ui32_index < SAVE2_LEN; ui32_index++)
    {
        g_pui8_mem[XFER + ui32_index] = (uint8_t)(ui32_index + MIX);
    }
    check(request(OP_WRITE, "D1SAV0.DSG", SAVE2_LEN) == 0, "D1SAV0.DSG not written again");
    ui32_len = card_file("D1SAV0.DSG");
    check((ui32_len == SAVE2_LEN) && (memcmp(g_pui8_file, &g_pui8_mem[XFER], SAVE2_LEN) == 0), "D1SAV0.DSG second version");
    memset(&g_pui8_mem[XFER], 0, SAVE_LEN);
    check((request(OP_READ, "D1SAV0.DSG", 0) == 0) && (mem32(MBOX + M_LEN) == SAVE2_LEN), "D1SAV0.DSG read back");
    check(memcmp(&g_pui8_mem[XFER], g_pui8_file, SAVE2_LEN) == 0, "D1SAV0.DSG read back contents");
    printf("  mailbox writes: new, replaced, read back\n");
/* Print Screen: a picture with a gradient and a palette in the screenshot block */
    for (ui32_index = 0; ui32_index < (SHOT_W * SHOT_H); ui32_index++)
    {
        g_pui8_mem[FB1 + ui32_index] = (uint8_t)((ui32_index % SHOT_W) + (ui32_index / SHOT_W));
    }
    set32(SHOT, 0x544F4853u);
    set32(SHOT + 4u, FB1);
    for (ui32_index = 0; ui32_index < (256u * 3u); ui32_index++)
    {
        g_pui8_mem[SHOT + 8u + ui32_index] = (uint8_t)ui32_index;
    }
    check(doom_screenshot(0, "SCRN0001BMP") == DOOM_OK, "screenshot");
    ui32_len = card_file("SCRN0001.BMP");
    check(ui32_len == BMP_LEN, "screenshot size");
/* the top row is the file's last; its first pixel is 0 + 0, the second 1 */
    check((g_pui8_file[BMP_LEN - SHOT_W] == 0) && (g_pui8_file[BMP_LEN - SHOT_W + 1u] == 1u), "screenshot pixels");
    check((g_ui32_mctl & 0x20000000u) == 0, "the game still held");
    printf("  Print Screen: SCRN0001.BMP, %u bytes\n", (unsigned)ui32_len);
    printf(g_i32_errors == 0 ? "PASS\n" : "FAIL (%d errors)\n", (int)g_i32_errors);
    fclose(g_ps_card);
    return (g_i32_errors == 0) ? 0 : ONE;
}
