/* amiga_test.cpp -- PC test of ESP32/v2/src/amiga.cpp (LAmiga): the firmware against a model of the Minimig core's */
/* two SPI ports (rtl/am_spi.v): */
/*   userio: reset control, settings, memory writes (into a 16 MB model of the Amiga's memory); */
/*   Paula: the status words, the disk status command, a track read (the data words after the status collected */
/*   as the disk DMA would take them) and a track write (words handed out of a model FIFO). */
/* Checks: the Kickstart in memory at F80000 and E00000, the vector table cleared, the settings sent while the CPU is */
/* held; the disk status after an insert; whole tracks read for several cylinders and sides (written to files for */
/* amiga_mfm.py, an independent AmigaDOS decoder); a written track decoded into the ADF on the card. */
/* Hard disk: a model of Gayle's IDE side (task file, 4096-word sector FIFO, busy / PIO-in / PIO-out / error bits as */
/* gayle.v, the CPU's side acting at every status poll): IDENTIFY, READ SECTORS (CHS), SET MULTIPLE + READ MULTIPLE */
/* (LBA), WRITE SECTORS read back, a command for the slave refused; "amiga mkhdf 20" makes AMIGA/HARDDISK.HDF, */
/* "amiga mkadf" AMIGA/BLANK.ADF. */
/* amiga_test CARD.IMG ADF_REFERENCE   (in the folder with write.mfm; writes trackNNN.mfm) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../ESP32/v2/src/hw.h"
#include "../../../ESP32/v2/src/fat.h"
#include "../../../ESP32/v2/src/amiga.h"
/* hw.h renames main for the ESP32; this is a program of its own */
#undef main

#define SECTOR_SIZE 512
#define SD_OK 0
#define SD_ERROR (-1)
#define YES 1
#define ONE 1
/* the model's memory (24-bit addresses) */
#define AM_MEM 0x1000000u
#define AM_MASK 0xFFFFFFu
/* registers */
#define R_TIMER 0x18
#define R_MCTL 0x48
/* the timer moves this much per read (a wait of 250 ms takes a few hundred reads) */
#define TIMER_STEP 100000u
/* userio commands */
#define OSD_RST 0x08u
#define OSD_WR 0x1Cu
#define OSD_CPU 0x14u
#define OSD_MEM 0x24u
/* reset bits: CPU held */
#define RST_HLT 0x04u
/* Kickstart places, sizes */
#define KICK_F8 0xF80000u
#define KICK_E0 0xE00000u
#define KICK_LEN 0x80000u
#define VECTOR_BYTES 1024u
/* Paula: status bits, the disk status command */
#define ST_RDTRK 0x01u
#define ST_WRTRK 0x02u
#define CMD_DISKS 0x10u
/* status words before the data, bytes per word */
#define STATUS_WORDS 3u
#define WORD_BYTES 2u
/* a track read: DMA length (words: a whole track and more, as trackdisk asks), sync */
#define DMA_WORDS 0x1A00u
#define SYNC 0x4489u
/* the model FIFO of a track write; most words kept of a read track */
#define TRACK_MAX 32768u
/* Paula's FIFO (words) */
#define FIFO_WORDS 2048u
/* calls of amiga_service at most for one track */
#define SERVICE_MAX 2000
/* tracks tested: cylinder * 2 + side */
#define N_TRACKS 5
/* bytes of the ADF reference */
#define ADF_LEN 901120u
/* the drives' bits in the disk status: present, writable */
#define DF0_IN 0x01u
#define DF0_WP 0x10u
/* the track written (and the file amiga_mfm.py makes) */
#define WRITE_TRACK 3u
/* sectors per track, bytes of a track in the file */
#define SECTORS 11u
#define TRACK_BYTES (SECTORS * SECTOR_SIZE)

#define OSD_HDD 0x54u
#define ST_IDECMD 0x04u
#define ST_IDEDAT 0x08u
#define GF_WORDS 4096u
#define SEC_WORDS 256u
#define HDF_SECTORS 4096u
#define CPU_BUF_WORDS (256u * 16u)

static FILE *g_ps_card;
static uint8_t *g_pui8_mem;
static uint32_t g_ui32_timer;
static uint32_t g_ui32_mctl;
static int32_t g_i32_errors;
/* userio: CPU held, settings sent while held, memory writes seen */
static bool g_b_held = true;
static int32_t g_i32_cfg_held;
static int32_t g_i32_cfg_free;
static uint32_t g_ui32_mem_bytes;
/* Paula: disk status, the request (read / write), its drive and track, words left, words collected */
static uint8_t g_ui8_disks;
static uint32_t g_ui32_req;
static uint32_t g_ui32_track;
static uint32_t g_ui32_left;
static uint8_t g_aui8_got[TRACK_MAX * WORD_BYTES];
static uint32_t g_ui32_got;
/* a track write: the FIFO's words and the read place */
static uint8_t g_aui8_wr[TRACK_MAX * WORD_BYTES];
static uint32_t g_ui32_wr_len;
static uint32_t g_ui32_wr_pos;
/* the hard disk setting sent */
static int32_t g_i32_hdd_cfg = -1;
/* Gayle: task file, FIFO, state bits, interrupts */
static uint8_t g_aui8_tfr[8];
static uint16_t g_aui16_gf[GF_WORDS];
static uint32_t g_ui32_gin;
static uint32_t g_ui32_gout;
static bool g_b_busy;
static bool g_b_pio_in;
static bool g_b_pio_out;
static bool g_b_gerr;
static uint32_t g_ui32_irqs;
/* the CPU's side: sectors still to read or write, its buffer, words in it */
static uint32_t g_ui32_cpu_left;
static bool g_b_cpu_write;
static uint16_t g_aui16_cpu[CPU_BUF_WORDS];
static uint32_t g_ui32_cpu_n;
static uint32_t g_ui32_cpu_wpos;

/* the card */
int32_t sd_read(uint32_t ui32_lba, uint8_t *pui8_buf)
{
    int32_t i32_result;

    i32_result = SD_ERROR;
    if (fseek(g_ps_card, (long)ui32_lba * SECTOR_SIZE, SEEK_SET) == 0)
    {
        if (fread(pui8_buf, SECTOR_SIZE, ONE, g_ps_card) == ONE)
        {
            i32_result = SD_OK;
        }
    }
    return i32_result;
}

int32_t sd_write(uint32_t ui32_lba, const uint8_t *pui8_buf)
{
    int32_t i32_result;

    i32_result = SD_ERROR;
    if (fseek(g_ps_card, (long)ui32_lba * SECTOR_SIZE, SEEK_SET) == 0)
    {
        if (fwrite(pui8_buf, SECTOR_SIZE, ONE, g_ps_card) == ONE)
        {
            i32_result = SD_OK;
        }
    }
    return i32_result;
}

/* registers: the timer runs, MCTL is kept */
uint32_t hw_rd(uint8_t ui8_reg)
{
    uint32_t ui32_value;

    ui32_value = 0;
    if (ui8_reg == R_TIMER)
    {
        g_ui32_timer += TIMER_STEP;
        ui32_value = g_ui32_timer;
    }
    return ui32_value;
}

void hw_wr(uint8_t ui8_reg, uint32_t ui32_value)
{
    if (ui8_reg == R_MCTL)
    {
        g_ui32_mctl = ui32_value;
    }
}

/* the status's hard disk line, kept for a check */
static char g_ac_hd_line[256];

void log_line(const char *pc_text)
{
    printf("  %s\n", pc_text);
    if (strstr(pc_text, "hard disk:") != NULL)
    {
        snprintf(g_ac_hd_line, sizeof(g_ac_hd_line), "%s", pc_text);
    }
}

/* the floppy image's place in the folder */
static int32_t adf_cb(const DIRENT *ps_entry, void *p_ctx)
{
    int32_t i32_stop;

    i32_stop = 0;
    if (memcmp(ps_entry->ac_sname, "TEST    ADF", FAT_NAME11_LEN) == 0)
    {
        *(uint32_t *)p_ctx = ps_entry->ui32_clus;
        i32_stop = YES;
    }
    return i32_stop;
}

void *ext_alloc(uint32_t ui32_size)
{
    return malloc(ui32_size);
}

/* the model of the core's userio port */
static void userio(const uint8_t *pui8_tx, uint8_t *pui8_rx, uint32_t ui32_n)
{
    uint32_t ui32_addr;
    uint32_t ui32_i;

    ui32_addr = 0;
    if (pui8_tx[0] == OSD_RST)
    {
        g_b_held = (pui8_tx[YES] & RST_HLT) != 0;
    }
/* settings: counted by when they come */
    else if (pui8_tx[0] == OSD_HDD)
    {
        g_i32_hdd_cfg = pui8_tx[YES];
    }
    else if ((pui8_tx[0] == OSD_CPU) || (pui8_tx[0] == OSD_MEM))
    {
        if (g_b_held)
        {
            g_i32_cfg_held++;
        }
        else
        {
            g_i32_cfg_free++;
        }
    }
/* a memory write: address low byte first, then words high byte first */
    else if (pui8_tx[0] == OSD_WR)
    {
        ui32_addr = (uint32_t)pui8_tx[1] | ((uint32_t)pui8_tx[2] << 8) | ((uint32_t)pui8_tx[3] << 16) | ((uint32_t)pui8_tx[4] << 24);
        if (!g_b_held)
        {
            printf("ERROR memory write while the CPU runs\n");
            g_i32_errors++;
        }
        for (ui32_i = 5; ui32_i < ui32_n; ui32_i++)
        {
            g_pui8_mem[(ui32_addr + ui32_i - 5) & AM_MASK] = pui8_tx[ui32_i];
            g_ui32_mem_bytes++;
        }
    }
    if (pui8_rx != NULL)
    {
        memset(pui8_rx, 0, ui32_n);
    }
}

/* Gayle's bits as gayle.v computes them */
static bool g_full(void)
{
    return (g_ui32_gin >> 8) != (g_ui32_gout >> 8);
}

static bool g_drq(void)
{
    return (g_full() && g_b_pio_in) || (!g_full() && g_b_pio_out);
}

static bool g_bsy(void)
{
    return g_b_busy && !g_drq();
}

/* PIO-in ends when the drive is ready (neither busy nor asking for data) */
static void g_settle(void)
{
    if (!g_bsy() && !g_drq())
    {
        g_b_pio_in = false;
    }
}

/* the CPU writes a command into the task file */
static void g_command(uint8_t ui8_cmd, uint8_t ui8_count, uint8_t ui8_sector, uint32_t ui32_cyl, uint8_t ui8_dh,
                      uint32_t ui32_sectors, bool b_write)
{
    g_aui8_tfr[2] = ui8_count;
    g_aui8_tfr[3] = ui8_sector;
    g_aui8_tfr[4] = (uint8_t)ui32_cyl;
    g_aui8_tfr[5] = (uint8_t)(ui32_cyl >> 8);
    g_aui8_tfr[6] = ui8_dh;
    g_aui8_tfr[7] = ui8_cmd;
    g_b_busy = true;
    g_b_gerr = false;
    g_ui32_gin = 0;
    g_ui32_gout = 0;
    g_ui32_cpu_left = ui32_sectors;
    g_b_cpu_write = b_write;
    g_ui32_cpu_n = 0;
    g_ui32_irqs = 0;
}

/* the CPU's side, at each status poll: it takes a full sector, or gives one */
static void g_cpu(void)
{
    uint32_t ui32_i;

    if (!g_b_cpu_write && (g_ui32_cpu_left != 0) && g_b_pio_in && g_full())
    {
        for (ui32_i = 0; (ui32_i < SEC_WORDS) && (g_ui32_cpu_n < CPU_BUF_WORDS); ui32_i++)
        {
            g_aui16_cpu[g_ui32_cpu_n] = g_aui16_gf[g_ui32_gout & (GF_WORDS - 1)];
            g_ui32_cpu_n++;
            g_ui32_gout++;
        }
/* the last word of the last sector ends the command */
        g_ui32_cpu_left--;
        if (g_ui32_cpu_left == 0)
        {
            g_b_busy = false;
        }
    }
    else if (g_b_cpu_write && (g_ui32_cpu_left != 0) && g_b_pio_out && !g_full())
    {
        for (ui32_i = 0; ui32_i < SEC_WORDS; ui32_i++)
        {
            g_aui16_gf[g_ui32_gin & (GF_WORDS - 1)] = g_aui16_cpu[g_ui32_cpu_wpos];
            g_ui32_cpu_wpos++;
            g_ui32_gin++;
        }
        g_ui32_cpu_left--;
    }
    g_settle();
}

/* a hard disk transfer (command byte 8x, 9x, Ax, Bx, Fx): words from the fourth one on */
static void g_spi(const uint8_t *pui8_tx, uint8_t *pui8_rx, uint32_t ui32_n)
{
    uint32_t ui32_w;
    uint32_t ui32_idx;
    uint16_t ui16_in;
    uint16_t ui16_out;
    uint8_t ui8_cmd;

    ui8_cmd = pui8_tx[0] & 0xF0u;
    if (ui8_cmd == 0xF0u)
    {
        ui16_in = pui8_tx[1];
        if ((ui16_in & 0x80u) != 0)
        {
            g_b_busy = false;
            g_b_pio_out = false;
        }
        if (((ui16_in & 0x10u) != 0) && (g_b_busy || ((ui16_in & 0x80u) != 0)))
        {
            g_ui32_irqs++;
        }
        if (((ui16_in & 0x08u) != 0) && g_b_busy)
        {
            g_b_pio_in = true;
        }
        if (((ui16_in & 0x04u) != 0) && g_b_busy)
        {
            g_b_pio_out = true;
        }
        if (((ui16_in & 0x01u) != 0))
        {
            g_b_gerr = true;
        }
    }
    for (ui32_w = 3; (ui32_w * WORD_BYTES + ONE) < ui32_n; ui32_w++)
    {
        ui32_idx = ui32_w - 3;
        ui16_in = (uint16_t)((pui8_tx[ui32_w * WORD_BYTES] << 8) | pui8_tx[ui32_w * WORD_BYTES + ONE]);
        ui16_out = 0;
        if ((ui8_cmd == 0x80u) && (ui32_idx < 8))
        {
            ui16_out = (ui32_idx == 0) ? 0 : g_aui8_tfr[ui32_idx];
        }
        else if ((ui8_cmd == 0x90u) && (ui32_idx < 8))
        {
            g_aui8_tfr[ui32_idx] = (uint8_t)ui16_in;
        }
        else if (ui8_cmd == 0xA0u)
        {
            if (!g_b_pio_in)
            {
                printf("ERROR data for the CPU without PIO-in\n");
                g_i32_errors++;
            }
            g_aui16_gf[g_ui32_gin & (GF_WORDS - 1)] = ui16_in;
            g_ui32_gin++;
        }
        else if (ui8_cmd == 0xB0u)
        {
            ui16_out = g_aui16_gf[g_ui32_gout & (GF_WORDS - 1)];
            g_ui32_gout++;
        }
        if (pui8_rx != NULL)
        {
            pui8_rx[ui32_w * WORD_BYTES] = (uint8_t)(ui16_out >> 8);
            pui8_rx[ui32_w * WORD_BYTES + ONE] = (uint8_t)ui16_out;
        }
    }
    g_settle();
}

/* the model of the core's Paula port */
static void paula(const uint8_t *pui8_tx, uint8_t *pui8_rx, uint32_t ui32_n)
{
    uint16_t aui16_st[STATUS_WORDS];
    uint32_t ui32_w;
    uint32_t ui32_k;
    uint16_t ui16_out;

/* hard disk transfers go to Gayle */
    if ((ui32_n >= WORD_BYTES) && ((pui8_tx[0] & 0x80u) != 0))
    {
        if (pui8_rx != NULL)
        {
            memset(pui8_rx, 0, ui32_n);
        }
        g_spi(pui8_tx, pui8_rx, ui32_n);
        return;
    }
/* a status poll: the CPU's side acts first */
    g_cpu();
/* the status words as Paula sends them */
    aui16_st[0] = (uint16_t)((((0x1u << 4) | g_ui32_req | (g_bsy() ? ST_IDECMD : 0) | ((g_full() && g_b_pio_out) ? ST_IDEDAT : 0)) << 8) |
                             (g_ui32_track & 0xFFu));
    aui16_st[1] = SYNC;
    ui32_w = (g_ui32_wr_len - g_ui32_wr_pos) / WORD_BYTES;
    if (ui32_w > FIFO_WORDS)
    {
/* the FIFO holds 2048 words: the DMA fills it as it is emptied */
        ui32_w = FIFO_WORDS;
    }
    aui16_st[2] = (g_ui32_req == ST_WRTRK) ? (uint16_t)(0x8000u | ui32_w) : (uint16_t)(0x8000u | g_ui32_left);
/* the disk status command */
    if ((ui32_n >= WORD_BYTES) && (pui8_tx[0] == CMD_DISKS))
    {
        g_ui8_disks = pui8_tx[YES];
    }
    for (ui32_k = 0; ui32_k < ui32_n; ui32_k++)
    {
        ui32_w = ui32_k / WORD_BYTES;
        ui16_out = 0;
        if (ui32_w < STATUS_WORDS)
        {
            ui16_out = aui16_st[ui32_w];
        }
/* a read: words after the status go into the FIFO while the DMA wants them */
        else if (g_ui32_req == ST_RDTRK)
        {
            if ((g_ui32_left != 0) && (g_ui32_got < sizeof g_aui8_got))
            {
                g_aui8_got[g_ui32_got] = pui8_tx[ui32_k];
                g_ui32_got++;
                if ((ui32_k % WORD_BYTES) == ONE)
                {
                    g_ui32_left--;
                }
            }
        }
/* a write: words come out of the FIFO */
        else if (g_ui32_req == ST_WRTRK)
        {
            if (g_ui32_wr_pos + (ui32_k % WORD_BYTES) < g_ui32_wr_len)
            {
                ui16_out = (uint16_t)((g_aui8_wr[g_ui32_wr_pos] << 8) | g_aui8_wr[g_ui32_wr_pos + 1]);
            }
            if ((ui32_k % WORD_BYTES) == ONE)
            {
                g_ui32_wr_pos += WORD_BYTES;
            }
        }
        if (pui8_rx != NULL)
        {
            pui8_rx[ui32_k] = ((ui32_k % WORD_BYTES) == 0) ? (uint8_t)(ui16_out >> 8) : (uint8_t)ui16_out;
        }
    }
/* the DMA ends */
    if ((g_ui32_req == ST_RDTRK) && (g_ui32_left == 0))
    {
        g_ui32_req = 0;
    }
    if ((g_ui32_req == ST_WRTRK) && (g_ui32_wr_pos >= g_ui32_wr_len))
    {
        g_ui32_req = 0;
    }
}

/* esp_hw.cpp's link function, here the models */
int32_t amiga_spi(uint32_t ui32_sel, const uint8_t *pui8_tx, uint8_t *pui8_rx, uint32_t ui32_count)
{
    if (ui32_sel == AMIGA_SEL_USERIO)
    {
        userio(pui8_tx, pui8_rx, ui32_count);
    }
    else
    {
        paula(pui8_tx, pui8_rx, ui32_count);
    }
    return AMIGA_OK;
}

uint32_t amiga_spi_errors(void)
{
    return 0;
}

void amiga_sel_forget(void)
{
}

static void check(bool b_ok, const char *pc_what)
{
    if (!b_ok)
    {
        printf("ERROR %s\n", pc_what);
        g_i32_errors++;
    }
}

/* a whole track read as the disk DMA asks for it; written to trackNNN.mfm */
static void read_track(uint32_t ui32_track)
{
    char ac_name[32];
    FILE *ps_out;
    int32_t i32_n;

    g_ui32_req = ST_RDTRK;
    g_ui32_track = ui32_track;
    g_ui32_left = DMA_WORDS;
    g_ui32_got = 0;
    for (i32_n = 0; (i32_n < SERVICE_MAX) && (g_ui32_req != 0); i32_n++)
    {
        amiga_service();
    }
    check(g_ui32_req == 0, "track read not finished");
    snprintf(ac_name, sizeof ac_name, "track%03u.mfm", (unsigned)ui32_track);
    ps_out = fopen(ac_name, "wb");
    fwrite(g_aui8_got, 1, g_ui32_got, ps_out);
    fclose(ps_out);
    printf("track %u: %u bytes\n", (unsigned)ui32_track, (unsigned)g_ui32_got);
}

/* the test image's byte (amiga_mfm.py hdf_data) */
static uint8_t hdf_byte(uint32_t ui32_off)
{
    return (uint8_t)((((ui32_off >> 9) * 7u) + ((ui32_off & 511u) * 3u) + (ui32_off >> 17)) & 255u);
}

/* service until the command is over (Gayle not busy) */
static void hd_run(void)
{
    int32_t i32_n;

    for (i32_n = 0; (i32_n < SERVICE_MAX) && (g_b_busy || g_bsy()); i32_n++)
    {
        amiga_service();
    }
/* the CPU takes what is left in the buffer */
    for (i32_n = 0; (i32_n < SERVICE_MAX) && (g_ui32_cpu_left != 0) && !g_b_cpu_write && g_full(); i32_n++)
    {
        g_cpu();
    }
}

/* the CPU's buffer against image sectors from ui32_lba on; the bytes in FIFO words big-endian */
static void hd_check(uint32_t ui32_lba, uint32_t ui32_count, const char *pc_what)
{
    uint32_t ui32_i;
    uint32_t ui32_bad;
    uint32_t ui32_off;

    ui32_bad = 0;
    if (g_ui32_cpu_n != ui32_count * SEC_WORDS)
    {
        printf("  %s: %u words taken, error %d, busy %d, irqs %u\n", pc_what, (unsigned)g_ui32_cpu_n, (int)g_b_gerr, (int)g_b_busy,
               (unsigned)g_ui32_irqs);
    }
    check(g_ui32_cpu_n == ui32_count * SEC_WORDS, pc_what);
    for (ui32_i = 0; (ui32_i < g_ui32_cpu_n) && (ui32_i < ui32_count * SEC_WORDS); ui32_i++)
    {
        ui32_off = ui32_lba * SECTOR_SIZE + ui32_i * WORD_BYTES;
        if (g_aui16_cpu[ui32_i] != (uint16_t)((hdf_byte(ui32_off) << 8) | hdf_byte(ui32_off + ONE)))
        {
            ui32_bad++;
        }
    }
    if (ui32_bad != 0)
    {
        printf("ERROR %s: %u words wrong\n", pc_what, (unsigned)ui32_bad);
        g_i32_errors++;
    }
}

/* the hard disk */
static void hd_tests(void)
{
    uint32_t ui32_i;
    uint32_t ui32_w;
    uint16_t ui16_v;
    char ac_model[41];

    check(g_i32_hdd_cfg == 3, "hard disk setting: Gayle and the master drive");
/* IDENTIFY: words sent low byte first, so the CPU's word is the value byte-swapped */
    g_command(0xECu, 0, 0, 0, 0xA0u, 1, false);
    hd_run();
    check(!g_b_gerr && (g_ui32_cpu_n == SEC_WORDS), "IDENTIFY: one sector, no error");
    ui16_v = (uint16_t)((g_aui16_cpu[1] >> 8) | (g_aui16_cpu[1] << 8));
    ui32_w = (uint16_t)((g_aui16_cpu[3] >> 8) | (g_aui16_cpu[3] << 8));
    ui32_i = (uint16_t)((g_aui16_cpu[6] >> 8) | (g_aui16_cpu[6] << 8));
    printf("IDENTIFY: cylinders %u heads %u sectors %u\n", (unsigned)ui16_v, (unsigned)ui32_w, (unsigned)ui32_i);
    check((ui16_v == 16) && (ui32_w == 4) && (ui32_i == 63), "IDENTIFY geometry 16 / 4 / 63 for 2 MB");
    for (ui32_i = 0; ui32_i < 20; ui32_i++)
    {
        ui16_v = (uint16_t)((g_aui16_cpu[27 + ui32_i] >> 8) | (g_aui16_cpu[27 + ui32_i] << 8));
        ac_model[ui32_i * 2] = (char)(ui16_v >> 8);
        ac_model[ui32_i * 2 + 1] = (char)ui16_v;
    }
    ac_model[40] = 0;
    printf("IDENTIFY model: \"%s\"\n", ac_model);
    check(memcmp(ac_model, "LAmiga SD card hard disk", 24) == 0, "IDENTIFY model text");
/* READ SECTORS, CHS: cylinder 0, head 1, sector 5, three sectors = image sectors 67..69 */
    g_command(0x20u, 3, 5, 0, 0xA1u, 3, false);
    hd_run();
    hd_check(67, 3, "READ SECTORS CHS 0/1/5 x3");
    check(!g_b_gerr && (g_ui32_irqs >= 3), "READ SECTORS: an interrupt per sector, no error");
    check((g_aui8_tfr[3] == 7) && ((g_aui8_tfr[6] & 0x0Fu) == 1), "READ SECTORS: the task file at the last sector");
/* SET MULTIPLE 4, READ MULTIPLE LBA 1000, 10 sectors */
    g_command(0xC6u, 4, 0, 0, 0xA0u, 0, false);
    hd_run();
    check(!g_b_gerr, "SET MULTIPLE 4");
    g_command(0xC4u, 10, 1000 & 255, 1000 >> 8, 0xE0u, 10, false);
    hd_run();
    hd_check(1000, 10, "READ MULTIPLE LBA 1000 x10");
/* WRITE SECTORS LBA 2000, 2 sectors: the image's sectors 500, 501 written there, then read back */
    for (ui32_i = 0; ui32_i < 2 * SEC_WORDS; ui32_i++)
    {
        ui32_w = 500 * SECTOR_SIZE + ui32_i * WORD_BYTES;
        g_aui16_cpu[ui32_i] = (uint16_t)((hdf_byte(ui32_w) << 8) | hdf_byte(ui32_w + ONE));
    }
    g_ui32_cpu_wpos = 0;
    g_command(0x30u, 2, 2000 & 255, 2000 >> 8, 0xE0u, 2, true);
    hd_run();
    check(!g_b_gerr && (g_ui32_cpu_wpos == 2 * SEC_WORDS), "WRITE SECTORS LBA 2000 x2");
    g_command(0x20u, 2, 2000 & 255, 2000 >> 8, 0xE0u, 2, false);
    hd_run();
    hd_check(500, 2, "WRITE SECTORS read back");
/* a sector next to them untouched */
    g_command(0x20u, 1, 2002 & 255, 2002 >> 8, 0xE0u, 1, false);
    hd_run();
    hd_check(2002, 1, "sector after the written ones");
/* the status names the image found */
    g_ac_hd_line[0] = 0;
    amiga_console("");
    amiga_service();
    check(strstr(g_ac_hd_line, "TEST.HDF") != NULL, "status names TEST.HDF");
/* the slave drive: refused */
    g_command(0xECu, 0, 0, 0, 0xB0u, 0, false);
    hd_run();
    check(g_b_gerr, "slave drive refused");
/* a new image */
    amiga_console("mkhdf 20");
    amiga_service();
/* a blank floppy image */
    amiga_console("mkadf");
    amiga_service();
}

int main(int argc, char **argv)
{
    static const uint32_t aui32_tracks[N_TRACKS] = { 0, 1, 80, 81, 159 };
    FILE *ps_ref;
    FILE *ps_wr;
    uint8_t *pui8_rom;
    uint8_t *pui8_adf;
    uint32_t ui32_i;
    uint32_t ui32_clus;
    int32_t i32_result;

    g_ps_card = fopen(argv[1], "r+b");
    g_pui8_mem = (uint8_t *)calloc(AM_MEM, 1);
    pui8_rom = (uint8_t *)malloc(KICK_LEN);
    pui8_adf = (uint8_t *)malloc(ADF_LEN);
    ui32_clus = 0;
    if ((argc < 3) || (g_ps_card == NULL) || (fat_mount() != FAT_OK))
    {
        printf("ERROR card\n");
        return 1;
    }
/* the Kickstart of the card (made by the script: byte i = (i * 13 + (i >> 11)) & 255) */
    for (ui32_i = 0; ui32_i < KICK_LEN; ui32_i++)
    {
        pui8_rom[ui32_i] = (uint8_t)((ui32_i * 13u + (ui32_i >> 11)) & 255u);
    }
    memset(g_pui8_mem, 0xA5, VECTOR_BYTES);
    i32_result = amiga_start();
    check(i32_result == AMIGA_OK, "amiga_start");
    check(memcmp(g_pui8_mem + KICK_F8, pui8_rom, KICK_LEN) == 0, "Kickstart at F80000");
    check(memcmp(g_pui8_mem + KICK_E0, pui8_rom, KICK_LEN) == 0, "Kickstart at E00000");
    for (ui32_i = 0; ui32_i < VECTOR_BYTES; ui32_i++)
    {
        check(g_pui8_mem[ui32_i] == 0, "vector table cleared");
    }
    check((g_i32_cfg_held >= 2) && (g_i32_cfg_free == 0), "settings while the CPU is held");
    check(!g_b_held, "CPU running after the start");
    printf("Kickstart: %u bytes written, folder cluster %u\n", (unsigned)g_ui32_mem_bytes, (unsigned)amiga_folder());
/* the floppy image (its cluster from the folder) */
    ps_ref = fopen(argv[2], "rb");
    check((ps_ref != NULL) && (fread(pui8_adf, 1, ADF_LEN, ps_ref) == ADF_LEN), "reference ADF");
    if (ps_ref != NULL)
    {
        fclose(ps_ref);
    }
    (void)fat_list(amiga_folder(), adf_cb, &ui32_clus);
    check(ui32_clus != 0, "TEST.ADF in AMIGA");
    i32_result = amiga_insert(0, ui32_clus, ADF_LEN, false, "TEST.ADF");
    check(g_ui8_disks == (DF0_IN | DF0_WP), "floppy writes on by default: DF0 writable");
    amiga_console("fwrite off");
    i32_result = amiga_insert(0, ui32_clus, ADF_LEN, false, "TEST.ADF");
    check(g_ui8_disks == DF0_IN, "fwrite off: DF0 write-protected");
    amiga_console("fwrite on");
    i32_result = amiga_insert(0, ui32_clus, ADF_LEN, false, "TEST.ADF");
    check(i32_result == AMIGA_OK, "insert");
    check(g_ui8_disks == (DF0_IN | DF0_WP), "disk status: DF0 present and writable");
    check(amiga_insert(1, ui32_clus, ADF_LEN - SECTOR_SIZE, false, "BAD.ADF") == AMIGA_EADF, "a wrong size refused");
/* tracks read */
    for (ui32_i = 0; ui32_i < N_TRACKS; ui32_i++)
    {
        read_track(aui32_tracks[ui32_i]);
    }
/* a written track: the MFM the script made (writeNNN.mfm) through the FIFO */
    ps_wr = fopen("write.mfm", "rb");
    if (ps_wr != NULL)
    {
        g_ui32_wr_len = (uint32_t)fread(g_aui8_wr, 1, sizeof g_aui8_wr, ps_wr);
        fclose(ps_wr);
        g_ui32_wr_pos = 0;
        g_ui32_req = ST_WRTRK;
        g_ui32_track = WRITE_TRACK;
        for (ui32_i = 0; (ui32_i < (uint32_t)SERVICE_MAX) && (g_ui32_req != 0); ui32_i++)
        {
            amiga_service();
        }
/* one more call sees the DMA ended and writes the sectors */
        amiga_service();
        amiga_service();
        printf("track %u written: %u bytes through the FIFO\n", WRITE_TRACK, (unsigned)g_ui32_wr_pos);
    }
    hd_tests();
    fclose(g_ps_card);
    printf("%s (%d errors)\n", (g_i32_errors == 0) ? "PASS" : "FAIL", (int)g_i32_errors);
    return (g_i32_errors == 0) ? 0 : 1;
}
