/* quake_test.cpp -- PC test of LQuake's ESP32 side (quake.cpp, with cart.cpp, compiled as C++) */
/* */
/* The FPGA is a small model (as doom_test.cpp): the memory commands with the page field MCTL[6:0], a 32 MB */
/* memory, the mailbox bit (MSTAT / MCLR bit 0). The card is a FAT image made by the run script: */
/* QUAKE2/baseq2/pak0.pak (3 MB, a pattern), QUAKE2/baseq2/config.cfg, an empty QUAKE2/baseq2/save/current. */
/* Checks: the start (the folder found, MCTL = run); reads at offsets (forward, backward, 300 anywhere, at the end, the */
/* size only), a missing file and folder; a file written (new, then shorter over it) and read back; the */
/* folder's list; a delete; a write into a missing folder refused. */
/* Usage: quake_test card.img */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* the registers and the platform */
#include "../../../ESP32/v2/src/hw.h"
#include "../../../ESP32/v2/src/hal.h"
/* the code under test */
#include "../../../ESP32/v2/src/fat.h"
#include "../../../ESP32/v2/src/quake.h"
#include "../../../ESP32/v2/src/shot.h"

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
/* the timer: one millisecond per read */
#define TIMER_STEP 66000u
/* the machine's layout */
#define MBOX 0x00A60000u
#define XFER 0x00A61000u
#define MC_RUN 0x80000000u
/* mailbox fields and requests */
#define M_OP 0u
#define M_LEN 4u
#define M_RESULT 8u
#define M_ARG 12u
#define M_NAME 16u
#define PATH_MAX_Q 48u
#define OP_WRITE 2u
#define OP_READ_AT 3u
#define OP_DELETE 4u
#define OP_LIST 5u
#define R_OK 0
#define R_ENOFILE (-1)
/* the test files */
#define PAK_LEN 3145728u
#define PIECE 16384u
#define FAR_OFF 2000003u
#define FAR_LEN 1000u
#define NEAR_OFF 100u
#define TAIL_LEN 50u
#define SAVE_LEN 70000u
#define SAVE2_LEN 5000u
#define CFG_LEN 300u
/* reads all over the pak: how many, the longest, the pseudo-random numbers (a linear congruential sequence) */
#define RANDOM_READS 300u
#define RANDOM_LEN_MAX 70000u
#define LCG_SEED 12345u
#define LCG_MUL 1103515245u
#define LCG_ADD 12345u
#define LEN_SHIFT 8u
/* Print Screen: the block, a frame, the picture's size, the BMP's size and where its pixels start */
#define SHOT 0x00A60400u
#define SHOT_MAGIC 0x544F4853u
#define SHOT_FRAME_OFF 4u
#define SHOT_PAL_OFF 8u
#define SHOT_FB 0x00B20000u
#define SHOT_W 320u
#define SHOT_H 240u
#define SHOT_PAL_BYTES 768u
#define BMP_HEAD 1078u
#define BMP_LEN (BMP_HEAD + (SHOT_W * SHOT_H))
#define SHOT_PIX_X 5u

/* the modelled memory, a file of the tree */
static uint8_t *g_pui8_mem;
/* the card, the tree */
static FILE *g_ps_card;
/* the registers */
static uint32_t g_ui32_mctl;
static uint32_t g_ui32_dat;
static uint32_t g_ui32_mbox;
static uint32_t g_ui32_timer;
/* errors */
static int32_t g_i32_errors;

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

/* a check: said when it fails */
static void check(bool b_ok, const char *pc_what)
{
    if (!b_ok)
    {
        printf("  ERROR: %s\n", pc_what);
        g_i32_errors++;
    }
}

/* the pak's byte at a position (the run script's pattern) */
static uint8_t pak_byte(uint32_t ui32_pos)
{
    return (uint8_t)((ui32_pos * 7u + (ui32_pos >> 9)) & 255u);
}

/* a request through the mailbox, as the game makes it; its result */
static int32_t request(uint32_t ui32_op, const char *pc_path, uint32_t ui32_len, uint32_t ui32_arg)
{
    uint32_t ui32_index;

    memset(&g_pui8_mem[MBOX + M_NAME], 0, PATH_MAX_Q);
    for (ui32_index = 0; (pc_path[ui32_index] != '\0') && (ui32_index < (PATH_MAX_Q - ONE)); ui32_index++)
    {
        g_pui8_mem[MBOX + M_NAME + ui32_index] = (uint8_t)pc_path[ui32_index];
    }
    set32(MBOX + M_OP, ui32_op);
    set32(MBOX + M_LEN, ui32_len);
    set32(MBOX + M_ARG, ui32_arg);
    set32(MBOX + M_RESULT, 0x12345678u);
/* the game's request bit; the ESP32 answers in its main loop */
    g_ui32_mbox = ONE;
    quake_service();
    check(g_ui32_mbox == 0, "the request is answered");
    return (int32_t)mem32(MBOX + M_RESULT);
}

/* a read at an offset, checked against the pattern */
static void read_check(uint32_t ui32_off, uint32_t ui32_len, uint32_t ui32_expect, const char *pc_what)
{
    uint32_t ui32_index;
    bool b_same;

    b_same = true;
    check(request(OP_READ_AT, "baseq2/pak0.pak", ui32_len, ui32_off) == R_OK, pc_what);
    check(mem32(MBOX + M_LEN) == ui32_expect, "the bytes read");
    check(mem32(MBOX + M_ARG) == PAK_LEN, "the pak's size");
    for (ui32_index = 0; ui32_index < ui32_expect; ui32_index++)
    {
        if (g_pui8_mem[XFER + ui32_index] != pak_byte(ui32_off + ui32_index))
        {
            b_same = false;
        }
    }
    check(b_same, pc_what);
}

int main(int argc, char **argv)
{
    uint32_t ui32_index;
    uint32_t ui32_seed;
    uint32_t ui32_off;
    uint32_t ui32_len;
    bool b_same;

    g_i32_errors = 0;
    b_same = true;
    ui32_seed = 0;
    ui32_off = 0;
    ui32_len = 0;
    if (argc < 2)
    {
        printf("usage: quake_test card.img\n");
        return 2;
    }
    g_pui8_mem = (uint8_t *)calloc(MEM_LEN, 1);
    g_ps_card = fopen(argv[1], "r+b");
    if ((g_pui8_mem == NULL) || (g_ps_card == NULL) || (fat_mount() != FAT_OK))
    {
        printf("  ERROR: the card image\n");
        return 1;
    }
/* the start */
    check(quake_start() == QUAKE_OK, "QUAKE2 found");
    check((g_ui32_mctl & MC_RUN) != 0, "the CPU runs");
/* reads: the start, far on, back, the end, the size only */
    read_check(0, PIECE, PIECE, "the pak's first piece");
    read_check(FAR_OFF, FAR_LEN, FAR_LEN, "a piece far on");
    read_check(NEAR_OFF, FAR_LEN, FAR_LEN, "a piece back near the start");
    read_check(PAK_LEN - TAIL_LEN, PIECE, TAIL_LEN, "the last bytes");
    read_check(PAK_LEN + 1u, PIECE, 0, "behind the end");
/* reads anywhere, forwards and backwards (the pak's chain as a list: 6144 clusters of 512 bytes) */
    ui32_seed = LCG_SEED;
    for (ui32_index = 0; ui32_index < RANDOM_READS; ui32_index++)
    {
        ui32_seed = (ui32_seed * LCG_MUL) + LCG_ADD;
        ui32_off = ui32_seed % PAK_LEN;
        ui32_len = ((ui32_seed >> LEN_SHIFT) % RANDOM_LEN_MAX) + 1u;
        read_check(ui32_off, ui32_len, ((PAK_LEN - ui32_off) < ui32_len) ? (PAK_LEN - ui32_off) : ui32_len, "a read anywhere");
    }
    check(request(OP_READ_AT, "baseq2/pak0.pak", 0, 0) == R_OK, "the size only");
    check((mem32(MBOX + M_LEN) == 0) && (mem32(MBOX + M_ARG) == PAK_LEN), "the size, nothing read");
    check(request(OP_READ_AT, "baseq2/config.cfg", PIECE, 0) == R_OK, "the settings");
    check(mem32(MBOX + M_LEN) == CFG_LEN, "the settings' length");
    check(request(OP_READ_AT, "baseq2/pak1.pak", PIECE, 0) == R_ENOFILE, "a missing file");
    check(request(OP_READ_AT, "nothere/pak0.pak", PIECE, 0) == R_ENOFILE, "a missing folder");
/* a saved game: written, read back, written again shorter */
    for (ui32_index = 0; ui32_index < SAVE_LEN; ui32_index++)
    {
        g_pui8_mem[XFER + ui32_index] = (uint8_t)(ui32_index * 13u);
    }
    check(request(OP_WRITE, "baseq2/save/current/game.ssv", SAVE_LEN, 0) == R_OK, "a file written");
    memset(&g_pui8_mem[XFER], 0, SAVE_LEN);
    check(request(OP_READ_AT, "baseq2/save/current/game.ssv", SAVE_LEN, 0) == R_OK, "read back");
    check(mem32(MBOX + M_ARG) == SAVE_LEN, "its size");
    for (ui32_index = 0; ui32_index < SAVE_LEN; ui32_index++)
    {
        if (g_pui8_mem[XFER + ui32_index] != (uint8_t)(ui32_index * 13u))
        {
            b_same = false;
        }
    }
    check(b_same, "its bytes");
    check(request(OP_WRITE, "baseq2/save/current/game.ssv", SAVE2_LEN, 0) == R_OK, "written again, shorter");
    check(request(OP_READ_AT, "baseq2/save/current/game.ssv", 0, 0) == R_OK, "read again");
    check(mem32(MBOX + M_ARG) == SAVE2_LEN, "the new size");
/* the folder's list: the one file, then no more */
    check(request(OP_LIST, "baseq2/save/current", 0, 0) == R_OK, "the list's first file");
    check(strcmp((const char *)&g_pui8_mem[XFER], "game.ssv") == 0, "its name");
    check(request(OP_LIST, "baseq2/save/current", 0, 1) == R_ENOFILE, "no second file");
/* a delete; a write into a missing folder */
    check(request(OP_DELETE, "baseq2/save/current/game.ssv", 0, 0) == R_OK, "a delete");
    check(request(OP_READ_AT, "baseq2/save/current/game.ssv", 0, 0) == R_ENOFILE, "gone");
    check(request(OP_LIST, "baseq2/save/current", 0, 0) == R_ENOFILE, "an empty folder");
    check(request(OP_WRITE, "baseq2/nothere/x.sav", 10, 0) != R_OK, "no write into a missing folder");
/* the pak still reads after the writes */
    read_check(FAR_OFF, FAR_LEN, FAR_LEN, "the pak after the writes");
/* Print Screen: a picture (x + y) and a palette in the block; the BMP in QUAKE2, read back through the mailbox */
    for (ui32_index = 0; ui32_index < (SHOT_W * SHOT_H); ui32_index++)
    {
        g_pui8_mem[SHOT_FB + ui32_index] = (uint8_t)((ui32_index % SHOT_W) + (ui32_index / SHOT_W));
    }
    set32(SHOT, SHOT_MAGIC);
    set32(SHOT + SHOT_FRAME_OFF, SHOT_FB);
    for (ui32_index = 0; ui32_index < SHOT_PAL_BYTES; ui32_index++)
    {
        g_pui8_mem[SHOT + SHOT_PAL_OFF + ui32_index] = (uint8_t)ui32_index;
    }
    check(quake_screenshot(quake_folder(), "SCRN0001BMP") == FAT_OK, "screenshot");
    check(request(OP_READ_AT, "scrn0001.bmp", SHOT_PIX_X + 1u, BMP_HEAD) == R_OK, "screenshot read back");
    check(mem32(MBOX + M_ARG) == BMP_LEN, "screenshot size");
/* the file's first row = the picture's bottom row: x + 239 */
    check(g_pui8_mem[XFER + SHOT_PIX_X] == (uint8_t)(SHOT_PIX_X + SHOT_H - 1u), "screenshot pixels");
    printf("  Print Screen: SCRN0001.BMP, %u bytes\n", (unsigned)mem32(MBOX + M_ARG));
    fclose(g_ps_card);
    printf("  %s (%d errors)\n", (g_i32_errors == 0) ? "PASS" : "FAIL", (int)g_i32_errors);
    return (g_i32_errors == 0) ? 0 : 1;
}
