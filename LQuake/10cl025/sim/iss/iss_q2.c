/* iss_q2.c -- LQuake (from LDoom's ldoom_iss.c): instruction set simulator of the whole machine (PC test tool) */
/* */
/* Runs the real boot ROM (rtl/lq_boot.hex) and the real program (ISS_PROG=build/lquake.bin, or from a flash */
/* image) on an RV32IMF model of the VexRiscv with the machine's registers (sw/common/lquake_hw.h): flash */
/* SPI, video (frame switch at 60 Hz, palette), sound FIFO (written to a .wav), the drawing units behind */
/* ACC_LO / ACC_HI (each command done at once, its time on the units' own timeline; the costs measured on */
/* the RTL), the ESP32 mailbox (files in a PC folder, as the card's QUAKE2 folder), keys / pads / joysticks */
/* from a script. Environment: ISS_PROG, ISS_MHZ (CPU clock), ISS_CACHE_KB, ISS_SHOTFLIPS=a,b,c (shots by */
/* frame number); ISS_SPANLOG / ISS_BLOCKLOG / ISS_POLYLOG / ISS_ZLOG: test vectors for sim/rtl (the old */
/* register interface's builds only). */
/* */
/* Time: the CPU is counted in estimated cycles at 56 MHz: one per instruction, plus cache misses */
/* (4 KB direct-mapped instruction and data caches with 32-byte lines, as the VexRiscv), division, */
/* taken branches and uncached accesses. The estimate gives Doom's frame rate on the machine. */
/* */
/* iss_q2 BOOT.HEX FLASH.BIN x CARD_DIR SCRIPT OUT_DIR [max_seconds]   (the third argument is not used) */
/* script lines: <ms> keys|pads|joys <hex> | <ms> shot <name> | <ms> stats | <ms> quit */
#include <stdint.h>
#include <stdio.h>
#include <dirent.h>
#include <sys/stat.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
/* the machine's map */
#include "../../sw/common/lquake_hw.h"
/* LDoom's whole-file read (op 1), kept in the simulator */
#define MBOX_OP_READ 1u
#define MBOX_SIZE MBOX_ARG

/* the CPU's clock; the video's frame rate */
static unsigned long long CPU_HZ = 56000000ull;
static unsigned CACHE_LINES = 128u;
static uint64_t g_fp_ops = 0, g_fdiv = 0, g_misal = 0;
static uint64_t g_prof[262144];
/* instruction cache misses per instruction word (imiss.bin); ISS_PCTRACE: every 256th instruction's address in the */
/* profile's window (pctrace.bin: which functions run close together in time) */
static uint64_t g_imissprof[262144];
/* the watchpoint (ISS_WATCH) */
static uint32_t g_watch_a, g_watch_v; static int g_watch_on;
static FILE *g_ps_pctrace = NULL;
/* data cache misses per 32-byte line of the first 32 MB (dmiss.bin), in the profile's window */
static uint32_t g_dmissprof[1048576];
/* profile from this frame on (ISS_PROF_FROM, default 20) */
static uint64_t g_ui64_prof_from = 20u;
static uint64_t g_acc_busy = 0, g_acc_stall = 0, g_acc_px = 0;
/* the drawing units' busy time each (span, blocks, models, z spans) */
static uint64_t g_hw_ubusy[4];
/* each unit's own timeline: free from this cycle on */
static uint64_t g_hw_ufree[4];
#define FRAME_HZ 60ull
#define US_PER_S 1000000ull
#define MS_PER_S 1000ull
/* estimated extra cycles: a cache line refill, a division, a taken branch, an uncached access */
#define MISS_CYCLES 16ull
#define DIV_CYCLES 33ull
#define BRANCH_CYCLES 2ull
#define UNCACHED_CYCLES 10ull
/* caches: lines of 32 bytes, 128 lines */
#define LINE_SHIFT 5u
/* the flash */
#define FLASH_SIZE 0x800000u
#define FLASH_CMD_READ 0x03u
#define ADDR_BYTES 3u
#define BYTE_BITS 8u
#define BYTE_MASK 0xFFu
/* the boot ROM's words */
#define BOOT_WORDS 256u
/* the sound FIFO */
#define FIFO_SIZE 1024u
/* the frame */
#define PAL_ENTRIES 256u
#define RGB_BYTES 3u
#define RED_SHIFT 16u
#define GREEN_SHIFT 8u
/* WAV header size */
#define WAV_HEADER 44
/* script lines, names */
#define LINE_LEN 256
#define NAME_LEN 512
#define MAX_EVENTS 4096
/* the registers */
#define REGS 32
/* instruction fields */
#define OPC_MASK 0x7Fu
#define RD_SHIFT 7u
#define RS1_SHIFT 15u
#define RS2_SHIFT 20u
#define F3_SHIFT 12u
#define F7_SHIFT 25u
#define REG_MASK 0x1Fu
#define F3_MASK 0x7u
#define F7_MASK 0x7Fu
/* opcodes */
#define OP_LUI 0x37u
#define OP_AUIPC 0x17u
#define OP_JAL 0x6Fu
#define OP_JALR 0x67u
#define OP_BRANCH 0x63u
#define OP_LOAD 0x03u
#define OP_STORE 0x23u
#define OP_IMM 0x13u
#define OP_REG 0x33u
#define OP_FENCE 0x0Fu
#define OP_SYSTEM 0x73u
/* funct7: M extension, SUB / SRA */
#define F7_MULDIV 0x01u
#define F7_ALT 0x20u
/* CSRs */
#define CSR_MSTATUS 0x300u
#define CSR_MIE 0x304u
#define CSR_MTVEC 0x305u
#define CSR_MEPC 0x341u
#define CSR_MCAUSE 0x342u
#define CSR_MTVAL 0x343u
#define CSR_MIP 0x344u
#define MSTATUS_MIE 0x8u
#define MSTATUS_MPIE 0x80u
#define MIE_MTIE 0x80u
#define CAUSE_TIMER 0x80000007u
/* exceptions */
#define EXC_ILLEGAL 2u
#define EXC_BREAK 3u
#define EXC_LOAD_ALIGN 4u
#define EXC_LOAD_FAULT 5u
#define EXC_STORE_ALIGN 6u
#define EXC_STORE_FAULT 7u
#define EXC_ECALL 11u
/* system instructions */
#define SYS_ECALL 0x00000073u
#define SYS_EBREAK 0x00100073u
#define SYS_MRET 0x30200073u
#define SYS_WFI 0x10500073u
/* immediates */
#define IMM_I_SHIFT 20
#define UPPER_MASK 0xFFFFF000u
#define SHAMT_MASK 0x1Fu
/* the tick */
#define TICK_PERIOD_US (US_PER_S / TICK_HZ)
/* yes / no */
#define YES 1u
#define NO 0u

/* a script event */
typedef struct
{
    uint64_t ui64_ms;
    char ac_cmd[LINE_LEN];
    char ac_arg[LINE_LEN];
} event_t;

/* memories */
static uint8_t *g_pui8_sdram = NULL;
static uint8_t *g_pui8_flash = NULL;
static uint32_t g_aui32_boot[BOOT_WORDS];
/* the CPU */
static uint32_t g_aui32_x[REGS];
static uint32_t g_ui32_pc = 0;
static uint32_t g_ui32_mstatus = 0;
static uint32_t g_ui32_mie = 0;
static uint32_t g_ui32_mtvec = 0;
static uint32_t g_ui32_mepc = 0;
static uint32_t g_ui32_mcause = 0;
static uint32_t g_ui32_mtval = 0;
/* the time in cycles, instructions, cache tags */
static uint64_t g_ui64_cycles = 0;
static uint64_t g_ui64_instr = 0;
static uint32_t g_aui32_itag[2048];
static uint32_t g_aui32_dtag[2048];
static uint64_t g_ui64_imiss = 0;
static uint64_t g_ui64_dmiss = 0;
static uint64_t g_ui64_traps = 0;
/* the registers' state */
static uint32_t g_ui32_keys = 0;
static uint32_t g_ui32_pads = 0;
static uint32_t g_ui32_joys = 0;
static uint32_t g_ui32_vbase = FB0_BASE;
static uint32_t g_ui32_vnext = FB0_BASE;
static uint32_t g_ui32_vpending = NO;
static uint32_t g_ui32_frames = 0;
static uint32_t g_aui32_pal[PAL_ENTRIES];
static uint32_t g_ui32_tick_on = NO;
static uint32_t g_ui32_tick_pending = NO;
static uint64_t g_ui64_next_tick = 0;
static uint64_t g_ui64_next_frame = 0;
static uint32_t g_ui32_mbox = NO;
static uint32_t g_ui32_mctl = 0;
static uint32_t g_ui32_restart = NO;
/* the flash's SPI state: selected, the command, address bytes left, the address, the byte in */
static uint32_t g_ui32_fl_sel = NO;
static uint32_t g_ui32_fl_cmd = 0;
static uint32_t g_ui32_fl_abytes = 0;
static uint32_t g_ui32_fl_addr = 0;
static uint32_t g_ui32_fl_in = 0;
/* sound: the FIFO's level as last computed, when; the WAV file and its samples; OPL writes */
static uint64_t g_ui64_fifo_level = 0;
static uint64_t g_ui64_fifo_t = 0;
static FILE *g_ps_wav = NULL;
static uint32_t g_ui32_wav_samples = 0;
static FILE *g_ps_opl = NULL;
static uint64_t g_ui64_opl_writes = 0;
static uint64_t g_ui64_sfx_lost = 0;
/* the card folder, the output folder */
static const char *g_pc_card = NULL;
static const char *g_pc_out = NULL;
/* the script */
static event_t g_as_event[MAX_EVENTS];
static uint32_t g_ui32_events = 0;
/* frames drawn by the program (VBASE writes), when the last one was counted */
static uint64_t g_ui64_flips = 0;

/* the time in microseconds */
static uint64_t now_us(void)
{
/* local variables */
    uint64_t ui64_us;

/* start values */
    ui64_us = (g_ui64_cycles * US_PER_S) / CPU_HZ;
    return ui64_us;
}

/* a whole file read; its length */
static uint8_t *read_file(const char *pc_name, uint32_t *pui32_len)
{
/* local variables */
    FILE *ps_file;
    uint8_t *pui8_data;
    long i32_len;

/* start values */
    ps_file = fopen(pc_name, "rb");
    pui8_data = NULL;
    i32_len = 0;
    if (ps_file != NULL)
    {
        fseek(ps_file, 0, SEEK_END);
        i32_len = ftell(ps_file);
        fseek(ps_file, 0, SEEK_SET);
        pui8_data = (uint8_t *)malloc((size_t)i32_len + 1u);
        if (fread(pui8_data, 1, (size_t)i32_len, ps_file) != (size_t)i32_len)
        {
            free(pui8_data);
            pui8_data = NULL;
        }
        fclose(ps_file);
    }
    *pui32_len = (uint32_t)i32_len;
    return pui8_data;
}

/* the sound FIFO's level now (it empties at 11025 Hz) */
static uint64_t fifo_level(void)
{
/* local variables */
    uint64_t ui64_now;
    uint64_t ui64_played;

/* start values */
    ui64_now = now_us();
    ui64_played = ((ui64_now - g_ui64_fifo_t) * (uint64_t)SFX_RATE) / US_PER_S;
    if (ui64_played > 0)
    {
        g_ui64_fifo_level = (ui64_played >= g_ui64_fifo_level) ? 0 : (g_ui64_fifo_level - ui64_played);
        g_ui64_fifo_t = ui64_now;
    }
    return g_ui64_fifo_level;
}

/* a PC file of the card folder by its 8.3 name, any case: the full path */
static void card_path(const char *pc_name83, char *pc_path)
{
/* local variables */
    char ac_lower[NAME_LEN];
    uint32_t ui32_index;
    FILE *ps_try;

/* start values */
    ui32_index = 0;
    ps_try = NULL;
    snprintf(pc_path, NAME_LEN, "%s/%s", g_pc_card, pc_name83);
    ps_try = fopen(pc_path, "rb");
/* the upper case name, else the lower case one */
    if (ps_try == NULL)
    {
        for (ui32_index = 0; (pc_name83[ui32_index] != '\0') && (ui32_index < (NAME_LEN - 1u)); ui32_index++)
        {
            ac_lower[ui32_index] = (char)tolower((unsigned char)pc_name83[ui32_index]);
        }
        ac_lower[ui32_index] = '\0';
        snprintf(pc_path, NAME_LEN, "%s/%s", g_pc_card, ac_lower);
        ps_try = fopen(pc_path, "rb");
        if (ps_try == NULL)
        {
            snprintf(pc_path, NAME_LEN, "%s/%s", g_pc_card, pc_name83);
        }
    }
    if (ps_try != NULL)
    {
        fclose(ps_try);
    }
}

/* the ESP32's side of the mailbox: one request done at once */
static void mailbox(void)
{
/* local variables */
    uint32_t *pui32_box;
    char ac_name[49];
    char ac_path[NAME_LEN];
    uint8_t *pui8_data;
    uint32_t ui32_len;
    uint32_t ui32_max;
    FILE *ps_file;

/* start values */
    pui32_box = (uint32_t *)(g_pui8_sdram + MBOX_BASE);
    memcpy(ac_name, g_pui8_sdram + MBOX_BASE + MBOX_NAME, 48);
    ac_name[48] = '\0';
    card_path(ac_name, ac_path);
    pui8_data = NULL;
    ui32_len = 0;
    ui32_max = pui32_box[MBOX_LEN / 4u];
    ps_file = NULL;
/* delete (op 4), the folder's n-th file (op 5: MBOX_SIZE = n in, the name in the buffer) */
    if (pui32_box[MBOX_OP / 4u] == 4u)
    {
        remove(ac_path);
        pui32_box[MBOX_RESULT / 4u] = MBOX_OK;
        g_ui32_mbox = NO;
        return;
    }
    if (pui32_box[MBOX_OP / 4u] == 5u)
    {
        DIR *ps_dir = opendir(ac_path);
        struct dirent *ps_ent;
        uint32_t n = 0, want = pui32_box[MBOX_SIZE / 4u];
        pui32_box[MBOX_RESULT / 4u] = (uint32_t)MBOX_ENOFILE;
        while ((ps_dir != NULL) && ((ps_ent = readdir(ps_dir)) != NULL))
        {
            char ac_full[NAME_LEN + 64];
            struct stat s_st;
            snprintf(ac_full, sizeof ac_full, "%s/%s", ac_path, ps_ent->d_name);
            if ((stat(ac_full, &s_st) != 0) || !S_ISREG(s_st.st_mode)) continue;
            if (n++ == want)
            {
                size_t k;
                for (k = 0; (k < 63) && ps_ent->d_name[k]; k++) g_pui8_sdram[XFER_BASE + k] = (uint8_t)tolower((unsigned char)ps_ent->d_name[k]);
                g_pui8_sdram[XFER_BASE + k] = 0;
                pui32_box[MBOX_RESULT / 4u] = MBOX_OK;
                break;
            }
        }
        if (ps_dir != NULL) closedir(ps_dir);
        g_ui32_mbox = NO;
        return;
    }
/* read at an offset (op 3): MBOX_SIZE = offset in, size out */
    if (pui32_box[MBOX_OP / 4u] == 3u)
    {
        ps_file = fopen(ac_path, "rb");
        if (ps_file == NULL)
        {
            pui32_box[MBOX_RESULT / 4u] = (uint32_t)MBOX_ENOFILE;
        }
        else
        {
            uint32_t off = pui32_box[MBOX_SIZE / 4u];
            fseek(ps_file, 0, SEEK_END);
            ui32_len = (uint32_t)ftell(ps_file);
            fseek(ps_file, (long)off, SEEK_SET);
            if (ui32_max > XFER_MAX) ui32_max = XFER_MAX;
            pui32_box[MBOX_LEN / 4u] = (uint32_t)fread(g_pui8_sdram + XFER_BASE, 1, ui32_max, ps_file);
/* the request log (ISS_MBOXLOG = a file): time in us, the file, offset, asked, got */
            if (getenv("ISS_MBOXLOG") != NULL)
            {
                static FILE *ps_log = NULL;
                if (ps_log == NULL)
                {
                    ps_log = fopen(getenv("ISS_MBOXLOG"), "w");
                }
                if (ps_log != NULL)
                {
                    fprintf(ps_log, "%llu %s %u %u %u\n", (unsigned long long)now_us(), ac_name, (unsigned)off,
                            (unsigned)ui32_max, (unsigned)pui32_box[MBOX_LEN / 4u]);
                    fflush(ps_log);
                }
            }
            pui32_box[MBOX_SIZE / 4u] = ui32_len;
            pui32_box[MBOX_RESULT / 4u] = MBOX_OK;
            fclose(ps_file);
        }
        g_ui32_mbox = NO;
        return;
    }
/* read: as much as was asked for, and the size */
    if (pui32_box[MBOX_OP / 4u] == MBOX_OP_READ)
    {
        pui8_data = read_file(ac_path, &ui32_len);
        if (pui8_data == NULL)
        {
            pui32_box[MBOX_RESULT / 4u] = (uint32_t)MBOX_ENOFILE;
        }
        else if (ui32_len > XFER_MAX)
        {
            pui32_box[MBOX_RESULT / 4u] = (uint32_t)MBOX_ETOOBIG;
        }
        else
        {
            pui32_box[MBOX_SIZE / 4u] = ui32_len;
            if ((ui32_max != 0) && (ui32_max < ui32_len))
            {
                ui32_len = ui32_max;
            }
            memcpy(g_pui8_sdram + XFER_BASE, pui8_data, ui32_len);
            pui32_box[MBOX_LEN / 4u] = ui32_len;
            pui32_box[MBOX_RESULT / 4u] = MBOX_OK;
        }
        free(pui8_data);
    }
/* write */
    else if (pui32_box[MBOX_OP / 4u] == MBOX_OP_WRITE)
    {
        ps_file = fopen(ac_path, "wb");
        pui32_box[MBOX_RESULT / 4u] = (uint32_t)MBOX_EIO;
        if (ps_file != NULL)
        {
            fwrite(g_pui8_sdram + XFER_BASE, 1, ui32_max, ps_file);
            fclose(ps_file);
            pui32_box[MBOX_RESULT / 4u] = MBOX_OK;
        }
        printf("[iss] mailbox write %s (%u bytes): %d\n", ac_name, (unsigned)ui32_max, (int)pui32_box[MBOX_RESULT / 4u]);
    }
    g_ui32_mbox = NO;
}

/* the frame shown, as a PPM picture */
static uint32_t g_shot_base = 0xFFFFFFFFu;
static void shot(const char *pc_name)
{
/* local variables */
    char ac_path[NAME_LEN];
    FILE *ps_file;
    uint32_t ui32_index;
    uint32_t ui32_rgb;
    uint8_t aui8_px[RGB_BYTES];

/* start values */
    snprintf(ac_path, sizeof(ac_path), "%s/%s.ppm", g_pc_out, pc_name);
    ps_file = fopen(ac_path, "wb");
    ui32_index = 0;
    ui32_rgb = 0;
    if (ps_file != NULL)
    {
        fprintf(ps_file, "P6\n%d %d\n255\n", 320, 240);
        for (ui32_index = 0; ui32_index < 76800u; ui32_index++)
        {
            ui32_rgb = g_aui32_pal[g_pui8_sdram[(((g_shot_base != 0xFFFFFFFFu) ? g_shot_base : g_ui32_vbase) & 0x01FFFFFFu) + ui32_index]];
            aui8_px[0] = (uint8_t)(ui32_rgb >> RED_SHIFT);
            aui8_px[1] = (uint8_t)(ui32_rgb >> GREEN_SHIFT);
            aui8_px[2] = (uint8_t)ui32_rgb;
            fwrite(aui8_px, 1, RGB_BYTES, ps_file);
        }
        fclose(ps_file);
    }
    printf("[iss] %.3f s: shot %s (frame %u, flips %llu)\n", (double)now_us() / US_PER_S, ac_path, (unsigned)g_ui32_frames,
           (unsigned long long)g_ui64_flips);
}

/* the statistics so far */
static void stats(void)
{
    printf("[iss] %.3f s: %llu instructions, %llu cycles (%.2f per instruction), I$ misses %llu, D$ misses %llu, "
           "accelerator busy %llu, CPU waited %llu, pixels %llu, misaligned %llu, FP ops %llu, fdiv/fsqrt %llu, flips %llu, OPL writes %llu, sound samples %u (lost %llu)\n",
           (double)now_us() / US_PER_S, (unsigned long long)g_ui64_instr, (unsigned long long)g_ui64_cycles,
           (double)g_ui64_cycles / (double)(g_ui64_instr + 1u), (unsigned long long)g_ui64_imiss,
           (unsigned long long)g_ui64_dmiss, (unsigned long long)g_acc_busy, (unsigned long long)g_acc_stall, (unsigned long long)g_acc_px, (unsigned long long)g_misal, (unsigned long long)g_fp_ops, (unsigned long long)g_fdiv, (unsigned long long)g_ui64_flips,
           (unsigned long long)g_ui64_opl_writes, (unsigned)g_ui32_wav_samples, (unsigned long long)g_ui64_sfx_lost);
    printf("[iss] units busy: span %llu, blocks %llu, models %llu, z spans %llu\n", (unsigned long long)g_hw_ubusy[0], (unsigned long long)g_hw_ubusy[1], (unsigned long long)g_hw_ubusy[2], (unsigned long long)g_hw_ubusy[3]);
}


/* ---- the LQuake accelerators (evaluation model) ---- */
static uint32_t g_acc_p[32];
/* the units' command FIFO: its depth (lq_accel CQ_BITS; ISS_QDEPTH, at most 256) */
static uint64_t g_acc_free = 0, g_acc_q[256];
static uint32_t g_qdepth = 0;
static uint32_t g_acc_qi = 0;
static uint32_t g_tex_tag[256], g_src_tag[128];
static float g_sp[9]; static int32_t g_sadj, g_tadj, g_bbs, g_bbt, g_cw, g_sw; static uint32_t g_cb, g_vb;
static FILE *g_slog = NULL; static int g_slog_n = 0, g_slog_new = 1, g_slog_done = 0;
static uint8_t *mem8(uint32_t a) { return g_pui8_sdram + (a & 0x01FFFFFFu); }
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static uint32_t tex_miss(uint32_t *tags, uint32_t n, uint32_t a)
{
    uint32_t l = (a >> 5) % n, t = (a >> 5) + 1u;
    if (tags[l] == t) return 0;
    tags[l] = t; return 1;
}
static float ffrom(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static uint64_t acc_span_from(float sdivz, float tdivz, float zi, int32_t u, int32_t v, int32_t count);
static uint64_t acc_span(uint32_t uv, int32_t count)
{
    int32_t u = (int32_t)(uv & 0xFFFFu), v = (int32_t)(uv >> 16), spancount, s, t, snext = 0, tnext = 0, sstep = 0, tstep = 0;
    float du = (float)u, dv = (float)v, sdivz, tdivz, zi, z;
    uint8_t *pdest = mem8(g_vb + (uint32_t)(g_sw * v + u)); uint32_t cyc = 6;
    sdivz = g_sp[0] + dv * g_sp[2] + du * g_sp[1]; tdivz = g_sp[3] + dv * g_sp[5] + du * g_sp[4]; zi = g_sp[6] + dv * g_sp[8] + du * g_sp[7];
    if (g_slog == NULL && !g_slog_done && getenv("ISS_SPANLOG") && g_ui64_flips > 200u) { g_slog = fopen(getenv("ISS_SPANLOG"), "w"); g_slog_n = 0; g_slog_new = 1; }
    if (g_slog && g_slog_new)
    {
        float sv[6] = { g_sp[1] * 8, g_sp[4] * 8, g_sp[7] * 8, g_sp[1], g_sp[4], g_sp[7] };
        int k;
        for (k = 0; k < 6; k++) fprintf(g_slog, "P %d %x\n", 3 + k, fb(sv[k]));
        g_slog_new = 0;
        fprintf(g_slog, "P 9 %x\nP 10 %x\nP 11 %x\nP 12 %x\nP 13 %x\nP 14 %x\nP 15 %x\nP 16 %x\n", (unsigned)g_sadj, (unsigned)g_tadj,
                (unsigned)g_bbs, (unsigned)g_bbt, g_cb & 0x1FFFFFFu, (unsigned)g_cw, g_vb & 0x1FFFFFFu, (unsigned)g_sw);
    }
    if (g_slog) fprintf(g_slog, "P 0 %x\nP 1 %x\nP 2 %x\nS %d %d %d\n", fb(sdivz), fb(tdivz), fb(zi), u, v, count);
    return cyc - 6 + acc_span_from(sdivz, tdivz, zi, u, v, count);
}
static uint64_t acc_span_from(float sdivz, float tdivz, float zi, int32_t u, int32_t v, int32_t count)
{
    int32_t spancount, s, t, snext = 0, tnext = 0, sstep = 0, tstep = 0;
    float z;
    uint8_t *pdest = mem8(g_vb + (uint32_t)(g_sw * v + u)); uint32_t cyc = 6;
    z = (float)0x10000 / zi;
    s = (int32_t)(sdivz * z) + g_sadj; if (s > g_bbs) s = g_bbs; else if (s < 0) s = 0;
    t = (int32_t)(tdivz * z) + g_tadj; if (t > g_bbt) t = g_bbt; else if (t < 0) t = 0;
    do
    {
        spancount = (count >= 8) ? 8 : count; count -= spancount; cyc += 4;
        if (count)
        {
            sdivz += g_sp[1] * 8; tdivz += g_sp[4] * 8; zi += g_sp[7] * 8; z = (float)0x10000 / zi;
            snext = (int32_t)(sdivz * z) + g_sadj; if (snext > g_bbs) snext = g_bbs; else if (snext < 8) snext = 8;
            tnext = (int32_t)(tdivz * z) + g_tadj; if (tnext > g_bbt) tnext = g_bbt; else if (tnext < 8) tnext = 8;
            sstep = (snext - s) >> 3; tstep = (tnext - t) >> 3;
        }
        else
        {
            float m1 = (float)(spancount - 1);
            sdivz += g_sp[1] * m1; tdivz += g_sp[4] * m1; zi += g_sp[7] * m1; z = (float)0x10000 / zi;
            snext = (int32_t)(sdivz * z) + g_sadj; if (snext > g_bbs) snext = g_bbs; else if (snext < 8) snext = 8;
            tnext = (int32_t)(tdivz * z) + g_tadj; if (tnext > g_bbt) tnext = g_bbt; else if (tnext < 8) tnext = 8;
            if (spancount > 1) { sstep = (snext - s) / (spancount - 1); tstep = (tnext - t) / (spancount - 1); }
        }
        do
        {
            uint32_t a = g_cb + (uint32_t)((s >> 16) + (t >> 16) * g_cw);
            if (g_slog) fprintf(g_slog, "M %x %x\nW %x %x\n", a & 0x1FFFFFFu, *mem8(a), (unsigned)(pdest - g_pui8_sdram), *mem8(a));
            *pdest++ = *mem8(a); cyc += 1 + 20 * tex_miss(g_tex_tag, 256, a); g_acc_px++;
            s += sstep; t += tstep;
        } while (--spancount > 0);
        s = snext; t = tnext;
    } while (count > 0);
    return cyc;
}
static FILE *g_blog = NULL; static int g_blog_n = 0;
static uint64_t acc_blocks(void)
{
    uint64_t c0;
    uint32_t psource = g_acc_p[0], prowdest = g_acc_p[1], lp = g_acc_p[2], lw = g_acc_p[3], nv = g_acc_p[4];
    uint32_t sts = g_acc_p[5], srb = g_acc_p[6], smax = g_acc_p[7], sback = g_acc_p[8], cmap = g_acc_p[9], mip = g_acc_p[10];
    uint32_t n = 16u >> mip, sh = 4u - mip, v, i, b, cyc = 10;
    if ((g_blog == NULL) && (g_blog_n == 0) && getenv("ISS_BLOCKLOG") && (g_ui64_flips > 200u)) g_blog = fopen(getenv("ISS_BLOCKLOG"), "w");
    if (g_blog) { int k; for (k = 0; k <= 10; k++) fprintf(g_blog, "P %d %x\n", k, (k == 0 || k == 1 || k == 2 || k == 7 || k == 9) ? (g_acc_p[k] & 0x1FFFFFFu) : g_acc_p[k]); }
    c0 = 0;
    for (v = 0; v < nv; v++)
    {
        int32_t ll, lr, lls, lrs, lstep, light;
        memcpy(&ll, mem8(lp), 4); memcpy(&lr, mem8(lp + 4), 4);
        if (g_blog) fprintf(g_blog, "L %x %x\nL %x %x\n", lp & 0x1FFFFFFu, (unsigned)ll, (lp + 4) & 0x1FFFFFFu, (unsigned)lr);
        lp += lw * 4; cyc += 8;
        { int32_t a, c; memcpy(&a, mem8(lp), 4); memcpy(&c, mem8(lp + 4), 4); lls = (a - ll) >> sh; lrs = (c - lr) >> sh;
          if (g_blog) fprintf(g_blog, "L %x %x\nL %x %x\n", lp & 0x1FFFFFFu, (unsigned)a, (lp + 4) & 0x1FFFFFFu, (unsigned)c); }
        for (i = 0; i < n; i++)
        {
            lstep = (ll - lr) >> sh; light = lr;
            for (b = n; b-- > 0;)
            {
                uint8_t pix = *mem8(psource + b);
                if (g_blog) fprintf(g_blog, "M %x %x\nM %x %x\nW %x %x\n", (psource + b) & 0x1FFFFFFu, pix, (cmap + (uint32_t)((light & 0xFF00) + pix)) & 0x1FFFFFFu,
                                    *mem8(cmap + (uint32_t)((light & 0xFF00) + pix)), (prowdest + b) & 0x1FFFFFFu, *mem8(cmap + (uint32_t)((light & 0xFF00) + pix)));
                *mem8(prowdest + b) = *mem8(cmap + (uint32_t)((light & 0xFF00) + pix));
                light += lstep; g_acc_px++;
            }
            cyc += n + 2 + 20 * tex_miss(g_src_tag, 128, psource);
            psource += sts; lr += lrs; ll += lls; prowdest += srb;
        }
        if (psource >= smax) psource -= sback;
    }
    if (g_blog) { fprintf(g_blog, "G %u\n", (unsigned)cyc); if (++g_blog_n >= 1500) { fclose(g_blog); g_blog = NULL; } }
    (void)c0;
    return cyc;
}

static float g_zo, g_zu, g_zv; static uint32_t g_zb, g_zw; static uint32_t g_skin_tag[128], g_z_tag[64];
static FILE *g_plog = NULL, *g_zlog = NULL; static int g_plog_n = 0, g_zlog_n = 0;
static uint64_t acc_zspan(uint32_t uv, int32_t count)
{
    int32_t u = (int32_t)(uv & 0xFFFFu), v = (int32_t)(uv >> 16), izi, izistep;
    uint32_t a = g_zb + 2u * (g_zw * (uint32_t)v + (uint32_t)u);
    float zi = g_zo + (float)v * g_zv + (float)u * g_zu;
    uint64_t cyc = getenv("ISS_RTLCOST") ? (uint64_t)(6 + (count * 16) / 10) : (6 + (uint64_t)(count + 1) / 2);
    izistep = (int32_t)(g_zu * 0x8000 * 0x10000); izi = (int32_t)(zi * 0x8000 * 0x10000);
    if ((g_zlog == NULL) && (g_zlog_n == 0) && getenv("ISS_ZLOG") && (g_ui64_flips > 200u)) g_zlog = fopen(getenv("ISS_ZLOG"), "w");
    if (g_zlog) { fprintf(g_zlog, "Z %x %x %x %d\n", (unsigned)izi, (unsigned)izistep, a & 0x1FFFFFFu, count); if (++g_zlog_n >= 20000) { fclose(g_zlog); g_zlog = NULL; } }
    while (count-- > 0) { int16_t z = (int16_t)(izi >> 16); memcpy(mem8(a), &z, 2); if (g_zlog) fprintf(g_zlog, "Y %x %x\n", a & 0x1FFFFFFu, (unsigned)(uint16_t)z); a += 2; izi += izistep; }
    return cyc;
}
static uint64_t acc_poly(void)
{
    uint32_t pk = g_acc_p[0], ir = g_acc_p[14], cmap = g_acc_p[13];
    int32_t asp = (int32_t)g_acc_p[1], err = (int32_t)g_acc_p[2], up = (int32_t)g_acc_p[3], down = (int32_t)g_acc_p[4];
    int32_t extra = (int32_t)g_acc_p[5], base = (int32_t)g_acc_p[6], zs = (int32_t)g_acc_p[7], ls = (int32_t)g_acc_p[8];
    int32_t stw = (int32_t)g_acc_p[9], sf = (int32_t)g_acc_p[10], tf = (int32_t)g_acc_p[11], skw = (int32_t)g_acc_p[12];
    uint64_t cyc = 10;
    if ((g_plog == NULL) && (g_plog_n == 0) && getenv("ISS_POLYLOG") && (g_ui64_flips > 200u)) g_plog = fopen(getenv("ISS_POLYLOG"), "w");
    if (g_plog) { int q; for (q = 0; q <= 14; q++) fprintf(g_plog, "P %d %x\n", q, (q == 0 || q == 13 || q == 14) ? (g_acc_p[q] & 0x1FFFFFFu) : g_acc_p[q]); }
    for (;;)
    {
        int32_t w[8], lcount;
        memcpy(w, mem8(pk), 32); cyc += getenv("ISS_RTLCOST") ? 20 : 6;
        if (g_plog) { int q; for (q = 0; q < 8; q++) fprintf(g_plog, "L %x %x\n", (pk + 4u * q) & 0x1FFFFFFu, (unsigned)w[q]); }
        if (w[2] == -999999) break;
        lcount = asp - w[2];
        err += up;
        if (err >= 0) { asp += extra; err -= down; } else asp += base;
        if (lcount)
        {
            uint32_t pd = (uint32_t)w[0], pz = (uint32_t)w[1], pt = (uint32_t)w[3];
            int32_t lsf = w[4], ltf = w[5], ll = w[6], lzi = w[7];
            do
            {
                int16_t z; memcpy(&z, mem8(pz), 2);
                if (g_plog) fprintf(g_plog, "Z %x %x\nT %x %x\n", pz & 0x1FFFFFFu, (unsigned)(uint16_t)z, pt & 0x1FFFFFFu, *mem8(pt));
                cyc += 1 + 20 * tex_miss(g_skin_tag, 128, pt) + 20 * tex_miss(g_z_tag, 64, pz);
                if ((lzi >> 16) >= z)
                {
                    uint8_t t = *mem8(pt);
                    *mem8(pd) = ir ? *mem8(cmap + *mem8(ir + t)) : *mem8(cmap + (uint32_t)(t + (ll & 0xFF00)));
                    z = (int16_t)(lzi >> 16); memcpy(mem8(pz), &z, 2);
                    if (g_plog) fprintf(g_plog, "C %x %x\nW %x %x\nY %x %x\n", (ir ? (cmap + *mem8(ir + t)) : (cmap + (uint32_t)(t + (ll & 0xFF00)))) & 0x1FFFFFFu, *mem8(pd),
                                        pd & 0x1FFFFFFu, *mem8(pd), pz & 0x1FFFFFFu, (unsigned)(uint16_t)z);
                }
                pd++; lzi += zs; pz += 2; ll += ls; pt += (uint32_t)stw; lsf += sf; pt += (uint32_t)(lsf >> 16); lsf &= 0xFFFF;
                ltf += tf; if (ltf & 0x10000) { pt += (uint32_t)skw; ltf &= 0xFFFF; }
                g_acc_px++;
            } while (--lcount);
        }
        pk += 32;
    }
    if (g_plog) { fprintf(g_plog, "G %u %u\n", (unsigned)cyc, ir); if (++g_plog_n >= 3000) { fclose(g_plog); g_plog = NULL; } }
    return cyc;
}
/* a command: done at once (memory), its time on the accelerator's own timeline; a full FIFO stops the CPU */
static void acc_go(uint32_t cmd)
{
    uint64_t c = 2, start;
    uint32_t k;
    if (g_acc_q[g_acc_qi] > g_ui64_cycles) { g_acc_stall += g_acc_q[g_acc_qi] - g_ui64_cycles; g_ui64_cycles = g_acc_q[g_acc_qi]; }
    if (cmd == 1u)
    {
        for (k = 0; k < 9; k++) g_sp[k] = ffrom(g_acc_p[k]);
        g_sadj = (int32_t)g_acc_p[9]; g_tadj = (int32_t)g_acc_p[10]; g_bbs = (int32_t)g_acc_p[11]; g_bbt = (int32_t)g_acc_p[12];
        g_cb = g_acc_p[13]; g_cw = (int32_t)g_acc_p[14]; g_vb = g_acc_p[15]; g_sw = (int32_t)g_acc_p[16];
    }
    else if (cmd == 2u)
    {
        c = acc_span(g_acc_p[20], (int32_t)g_acc_p[21]);
        if (g_slog) { g_slog_n++; if (g_slog_n >= 4000) { fclose(g_slog); g_slog = NULL; g_slog_done = 1; } }
    }
    if (cmd == 1u) g_slog_new = 1;
    else if (cmd == 3u) c = acc_blocks();
    else if (cmd == 4u) { g_zo = ffrom(g_acc_p[0]); g_zu = ffrom(g_acc_p[1]); g_zv = ffrom(g_acc_p[2]); g_zb = g_acc_p[3]; g_zw = g_acc_p[4]; }
    else if (cmd == 5u) c = acc_zspan(g_acc_p[20], (int32_t)g_acc_p[21]);
    else if (cmd == 6u) c = acc_poly();
    c = c * 5 / 4;
    start = (g_acc_free > g_ui64_cycles) ? g_acc_free : g_ui64_cycles;
    g_acc_free = start + c; g_acc_busy += c;
    g_acc_q[g_acc_qi] = g_acc_free; g_acc_qi = (g_acc_qi + 1u) % 32u;
}
/* ---- the LQuake machine's units behind ACC_LO / ACC_HI (lq_accel): commands of 64 bits ---- */
static uint32_t g_hw_lo, g_hw_unit, g_hw_sp[32], g_hw_bk[16], g_hw_po[16];
static int32_t g_hw_zstep, g_hw_izi;
/* the z unit's z buffer place and width (spans by place: lq_zspan K_PLACE) */
static uint32_t g_hw_zbase, g_hw_zw;
/* ISS_WATCH=hex address: every change of that word by a unit command or a CPU store is printed */
static void watch_check(const char *who, uint32_t a, uint32_t b)
{
    uint32_t v;
    if (g_watch_on == 0) { g_watch_on = (getenv("ISS_WATCH") != NULL) ? 1 : -1; if (g_watch_on) { g_watch_a = (uint32_t)strtoul(getenv("ISS_WATCH"), NULL, 16); memcpy(&g_watch_v, mem8(g_watch_a), 4); } }
    if (g_watch_on < 0) return;
    memcpy(&v, mem8(g_watch_a), 4);
    if (v != g_watch_v) { printf("[watch] %08x: %08x -> %08x by %s %08x %08x, flip %llu, pc %08x\n", g_watch_a, g_watch_v, v, who, a, b, (unsigned long long)g_ui64_flips, g_ui32_pc); g_watch_v = v; }
}
static void hw_exec_(uint32_t hi, uint32_t lo);
static void hw_exec(uint32_t hi, uint32_t lo)
{
    watch_check("cpu-before-cmd", hi, lo);
    hw_exec_(hi, lo);
    watch_check("unit-cmd", hi, lo);
}
static void hw_exec_(uint32_t hi, uint32_t lo)
{
    uint32_t unit = (hi >> 28) & 3u, kind = hi >> 30, k;
    uint64_t c = 1, start;
    if (g_acc_q[g_acc_qi] > g_ui64_cycles) { g_acc_stall += g_acc_q[g_acc_qi] - g_ui64_cycles; g_ui64_cycles = g_acc_q[g_acc_qi]; }
/* test vectors for sim/rtl (ISS_SPANLOG, ISS_ZLOG): from frame 200 on, 4000 spans / 20000 z spans */
    if ((unit == 0u) && (g_slog == NULL) && !g_slog_done && getenv("ISS_SPANLOG") && (g_ui64_flips > 200u)) { g_slog = fopen(getenv("ISS_SPANLOG"), "w"); g_slog_n = 0; }
    if ((unit == 3u) && (g_zlog == NULL) && (g_zlog_n == 0) && getenv("ISS_ZLOG") && (g_ui64_flips > 200u)) g_zlog = fopen(getenv("ISS_ZLOG"), "w");
    if ((unit == 0u) && (kind == 1u) && (g_slog != NULL)) fprintf(g_slog, "P %u %x\n", hi & 31u, ((hi & 31u) == 13u || (hi & 31u) == 15u) ? (lo & 0x1FFFFFFu) : lo);
    if ((unit == 0u) && (kind == 2u) && (g_slog != NULL)) fprintf(g_slog, "S %u %u %u\n", lo & 1023u, (lo >> 10) & 1023u, (lo >> 20) & 1023u);
    if ((unit == 3u) && (kind == 2u) && (g_zlog != NULL)) fprintf(g_zlog, "Z %x %x %x %u\n", (unsigned)g_hw_izi, (unsigned)g_hw_zstep, lo & 0x1FFFFFFu, hi & 1023u);
    if (kind == 1u)
    {
        if (unit == 0u) g_hw_sp[hi & 31u] = lo;
        else if (unit == 1u) g_hw_bk[hi & 15u] = lo;
        else if (unit == 2u) g_hw_po[hi & 15u] = lo;
        else if ((hi & 15u) == 0u) g_hw_zstep = (int32_t)lo;
        else if ((hi & 15u) == 1u) g_hw_izi = (int32_t)lo;
        else if ((hi & 15u) == 2u) g_hw_zbase = lo & 0x1FFFFFEu;
        else g_hw_zw = lo & 1023u;
    }
    else if ((unit == 0u) && (kind == 2u))
    {
        g_sp[1] = ffrom(g_hw_sp[6]); g_sp[4] = ffrom(g_hw_sp[7]); g_sp[7] = ffrom(g_hw_sp[8]);
        g_sadj = (int32_t)g_hw_sp[9]; g_tadj = (int32_t)g_hw_sp[10]; g_bbs = (int32_t)g_hw_sp[11]; g_bbt = (int32_t)g_hw_sp[12];
        g_cb = g_hw_sp[13]; g_cw = (int32_t)g_hw_sp[14]; g_vb = g_hw_sp[15]; g_sw = (int32_t)g_hw_sp[16];
        {
/* the span's start values from the surface's gradients (P17 .. P22 origins and v steps, P6 .. P8 u steps) */
            float du = (float)(lo & 1023u), dv = (float)((lo >> 10) & 1023u);
            float sz = ffrom(g_hw_sp[17]) + dv * ffrom(g_hw_sp[20]) + du * ffrom(g_hw_sp[6]);
            float tz = ffrom(g_hw_sp[18]) + dv * ffrom(g_hw_sp[21]) + du * ffrom(g_hw_sp[7]);
            float zz = ffrom(g_hw_sp[19]) + dv * ffrom(g_hw_sp[22]) + du * ffrom(g_hw_sp[8]);
            c = 13 + acc_span_from(sz, tz, zz, (int32_t)(lo & 1023u), (int32_t)((lo >> 10) & 1023u), (int32_t)((lo >> 20) & 1023u));
        }
        if (g_slog) { g_slog_n++; if (g_slog_n >= 4000) { fclose(g_slog); g_slog = NULL; g_slog_done = 1; } }
    }
    else if ((unit == 1u) && (kind == 3u))
    {
        for (k = 0; k <= 10u; k++) g_acc_p[k] = g_hw_bk[k];
        c = acc_blocks();
    }
    else if ((unit == 1u) && (kind == 0u)) c = 11000;
    else if ((unit == 2u) && (kind == 3u))
    {
        for (k = 0; k <= 12u; k++) g_acc_p[k] = g_hw_po[k];
        g_acc_p[13] = g_hw_bk[9]; g_acc_p[14] = 0;
        c = acc_poly();
    }
    else if ((unit == 3u) && (kind == 3u))
    {
/* a span by place: izi in the low word, count / v / u in the high word, the address from the z buffer's place */
        uint32_t n = (hi >> 17) & 1023u, v = (hi >> 9) & 255u, u = hi & 511u;
        uint32_t a = (g_hw_zbase + 2u * (v * g_hw_zw + u)) & 0x1FFFFFFu;
        int32_t izi = (int32_t)lo;
        if (g_zlog) fprintf(g_zlog, "Q %x %x %x %u %u %u %u\n", (unsigned)izi, (unsigned)g_hw_zstep, g_hw_zbase, g_hw_zw, v, u, n);
        c = 7 + (n * 16u) / 10u;
        while (n-- > 0) { int16_t z = (int16_t)(izi >> 16); memcpy(mem8(a), &z, 2); if (g_zlog) fprintf(g_zlog, "Y %x %x\n", a & 0x1FFFFFFu, (unsigned)(uint16_t)z); a += 2; izi += g_hw_zstep; }
        if (g_zlog) { if (++g_zlog_n >= 20000) { fclose(g_zlog); g_zlog = NULL; } }
    }
    else if ((unit == 3u) && (kind == 2u))
    {
        uint32_t a = lo & 0x1FFFFFFu, n = hi & 1023u;
        c = 6 + (n * 16u) / 10u;
        while (n-- > 0) { int16_t z = (int16_t)(g_hw_izi >> 16); memcpy(mem8(a), &z, 2); if (g_zlog) fprintf(g_zlog, "Y %x %x\n", a & 0x1FFFFFFu, (unsigned)(uint16_t)z); a += 2; g_hw_izi += g_hw_zstep; }
        if (g_zlog) { if (++g_zlog_n >= 20000) { fclose(g_zlog); g_zlog = NULL; } }
    }
    c = c * 5 / 4;
    if (getenv("ISS_UNITFREE")) c = 0;
/* a unit starts when it is free and the units it must wait for are (spans and z spans draw together) */
    start = (g_hw_ufree[unit] > g_ui64_cycles) ? g_hw_ufree[unit] : g_ui64_cycles;
    for (k = 0; k < 4u; k++)
    {
        if ((k != unit) && !(((k == 0u) && (unit == 3u)) || ((k == 3u) && (unit == 0u))) && (g_hw_ufree[k] > start)) start = g_hw_ufree[k];
    }
    g_hw_ufree[unit] = start + c; g_acc_busy += c; g_hw_ubusy[unit] += c;
    if (g_hw_ufree[unit] > g_acc_free) g_acc_free = g_hw_ufree[unit];
    if (g_qdepth == 0u) g_qdepth = getenv("ISS_QDEPTH") ? (uint32_t)atoi(getenv("ISS_QDEPTH")) : 256u;
    g_acc_q[g_acc_qi] = g_hw_ufree[unit]; g_acc_qi = (g_acc_qi + 1u) % g_qdepth;
}
/* ISS_DEFER: the commands wait in a queue of the FIFO's depth as in lq_accel (done when it is full or the CPU reads */
/* ACC_HI), so the CPU runs ahead of the units as on the FPGA; without it each command is done at once */
static uint32_t g_dq_hi[256], g_dq_lo[256], g_dq_n = 0, g_dq_r = 0;
static int g_dq_on = -1;
static void hw_drain(void)
{
    while (g_dq_n > 0u) { hw_exec(g_dq_hi[g_dq_r], g_dq_lo[g_dq_r]); g_dq_r = (g_dq_r + 1u) % 256u; g_dq_n--; }
}
static void hw_cmd(uint32_t hi, uint32_t lo)
{
    if (g_dq_on < 0) g_dq_on = (getenv("ISS_DEFER") != NULL);
    if (!g_dq_on) { hw_exec(hi, lo); return; }
    if (g_qdepth == 0u) g_qdepth = getenv("ISS_QDEPTH") ? (uint32_t)atoi(getenv("ISS_QDEPTH")) : 256u;
    if (g_dq_n == g_qdepth) { hw_exec(g_dq_hi[g_dq_r], g_dq_lo[g_dq_r]); g_dq_r = (g_dq_r + 1u) % 256u; g_dq_n--; }
    g_dq_hi[(g_dq_r + g_dq_n) % 256u] = hi; g_dq_lo[(g_dq_r + g_dq_n) % 256u] = lo; g_dq_n++;
}
static void acc_sync(void)
{
    if (g_acc_free > g_ui64_cycles) { g_acc_stall += g_acc_free - g_ui64_cycles; g_ui64_cycles = g_acc_free; }
}
/* a register read */
static uint32_t io_read(uint32_t ui32_off)
{
/* local variables */
    uint32_t ui32_value;

/* start values */
    ui32_value = 0;
    g_ui64_cycles += 3;
    if (ui32_off == 0xD4u) { hw_drain(); acc_sync(); }
    switch (ui32_off)
    {
        case R_ID: ui32_value = LQUAKE_ID; break;
        case R_USEC: ui32_value = (uint32_t)now_us(); break;
        case R_KEYS: ui32_value = g_ui32_keys; break;
        case R_PADS: ui32_value = g_ui32_pads; break;
        case R_JOYS: ui32_value = g_ui32_joys; break;
        case R_VBASE: ui32_value = (g_ui32_frames & VBASE_FRAMES) | ((g_ui32_vpending == YES) ? VBASE_PENDING : 0); break;
        case R_SFX: ui32_value = (uint32_t)(FIFO_SIZE - fifo_level()); break;
        case R_OPL: ui32_value = 0; break;
        case R_FLASH: ui32_value = g_ui32_fl_in; break;
        case R_MBOX: ui32_value = g_ui32_mbox; break;
        case R_MCTL: ui32_value = g_ui32_mctl; break;
        case R_TICK: ui32_value = g_ui32_tick_pending; break;
        default: ui32_value = 0; break;
    }
    return ui32_value;
}

/* one byte through the flash's SPI port */
static void flash_byte(uint32_t ui32_out)
{
    g_ui32_fl_in = BYTE_MASK;
/* the command, the address, then the data */
    if (g_ui32_fl_cmd == 0)
    {
        g_ui32_fl_cmd = ui32_out;
        g_ui32_fl_abytes = ADDR_BYTES;
        g_ui32_fl_addr = 0;
    }
    else if ((g_ui32_fl_cmd == FLASH_CMD_READ) && (g_ui32_fl_abytes > 0))
    {
        g_ui32_fl_addr = (g_ui32_fl_addr << BYTE_BITS) | ui32_out;
        g_ui32_fl_abytes--;
    }
    else if (g_ui32_fl_cmd == FLASH_CMD_READ)
    {
        g_ui32_fl_in = g_pui8_flash[g_ui32_fl_addr % FLASH_SIZE];
        g_ui32_fl_addr++;
    }
}

/* a register written */
static void io_write(uint32_t ui32_off, uint32_t ui32_value)
{
/* local variables */
    uint8_t aui8_rec[2];
    int16_t i16_sample;

/* start values */
    i16_sample = 0;
    g_ui64_cycles += 3;
/* the drawing units: a command (ACC_LO, ACC_HI), or a parameter through the window (0x80 .. 0xCC) */
    if (ui32_off == 0xD0u) g_hw_lo = ui32_value;
    if (ui32_off == 0xD4u) { g_hw_unit = (ui32_value >> 28) & 3u; hw_cmd(ui32_value, g_hw_lo); }
    if ((ui32_off >= 0x80u) && (ui32_off <= 0xCCu)) hw_cmd(0x40000000u | (g_hw_unit << 28) | ((ui32_off - 0x80u) / 4u), ui32_value);
    if (ui32_off == 0xD8u) hw_cmd(0x80000000u, ui32_value);
    switch (ui32_off)
    {
        case R_CTRL:
            if ((ui32_value & CTRL_RESTART) != 0)
            {
                g_ui32_restart = YES;
            }
            break;
        case R_VBASE:
            g_ui32_vnext = ui32_value; g_ui32_vpending = YES; g_ui64_flips++;
/* ISS_SHOTFLIPS=a,b,c: the frame handed over at these flips, as fNNNN.ppm */
            if (getenv("ISS_SHOTFLIPS") != NULL)
            {
                char ac_list[256], ac_n[32], *pc_t;
                snprintf(ac_list, sizeof(ac_list), "%s", getenv("ISS_SHOTFLIPS"));
                for (pc_t = strtok(ac_list, ","); pc_t != NULL; pc_t = strtok(NULL, ","))
                {
                    if ((unsigned long long)atoll(pc_t) == g_ui64_flips)
                    {
                        snprintf(ac_n, sizeof(ac_n), "f%04llu", g_ui64_flips);
                        g_shot_base = ui32_value; shot(ac_n); g_shot_base = 0xFFFFFFFFu;
                    }
                }
            }
            break;
        case R_PAL: g_aui32_pal[ui32_value >> PAL_INDEX_SHIFT] = ui32_value & 0xFFFFFFu; break;
        case R_SFX:
            if (fifo_level() < FIFO_SIZE)
            {
                g_ui64_fifo_level++;
                i16_sample = (int16_t)(ui32_value & 0xFFFFu);
                fwrite(&i16_sample, sizeof(i16_sample), 1, g_ps_wav);
                g_ui32_wav_samples++;
            }
            else
            {
                g_ui64_sfx_lost++;
            }
            break;
        case R_OPL:
            aui8_rec[0] = (uint8_t)((ui32_value & OPL_ADDR) != 0);
            aui8_rec[1] = (uint8_t)ui32_value;
            fwrite(aui8_rec, 1, sizeof(aui8_rec), g_ps_opl);
            g_ui64_opl_writes++;
            break;
        case R_FLASH:
            if ((ui32_value & FLASH_SEL) == 0)
            {
                g_ui32_fl_sel = NO;
                g_ui32_fl_cmd = 0;
            }
            else if ((ui32_value & FLASH_GO) != 0)
            {
                g_ui32_fl_sel = YES;
                flash_byte(ui32_value & FLASH_DATA);
            }
            break;
        case R_MBOX: g_ui32_mbox = YES; mailbox(); break;
        case R_TICK:
            g_ui32_tick_on = ((ui32_value & TICK_ON) != 0) ? YES : NO;
            if ((ui32_value & TICK_CLEAR) != 0)
            {
                g_ui32_tick_pending = NO;
            }
            break;
        case R_DEBUG: putchar((int)(ui32_value & BYTE_MASK)); break;
        default: break;
    }
}

/* a cache's lookup: YES on a miss (the line is then in) */
static uint32_t cache_miss(uint32_t *pui32_tags, uint32_t ui32_addr)
{
/* local variables */
    uint32_t ui32_line;
    uint32_t ui32_tag;
    uint32_t ui32_miss;

/* start values */
    ui32_line = (ui32_addr >> LINE_SHIFT) % CACHE_LINES;
    ui32_tag = (ui32_addr >> LINE_SHIFT) + 1u;
    ui32_miss = NO;
    if (pui32_tags[ui32_line] != ui32_tag)
    {
        pui32_tags[ui32_line] = ui32_tag;
        ui32_miss = YES;
    }
    return ui32_miss;
}

/* where a data address is in the SDRAM (NULL: not SDRAM); counts its cost */
static uint8_t *data_ptr(uint32_t ui32_addr, uint32_t ui32_store)
{
/* local variables */
    uint8_t *pui8_ptr;

/* start values */
    pui8_ptr = NULL;
    if (ui32_addr < SDRAM_SIZE)
    {
        pui8_ptr = g_pui8_sdram + ui32_addr;
        if ((ui32_store != NO) && (g_watch_on > 0) && ((ui32_addr & ~3u) == g_watch_a) && (g_ui64_flips >= 470u))
        {
            printf("[watch] cpu store to %08x at pc %08x, flip %llu, ra %08x\n", ui32_addr, g_ui32_pc, (unsigned long long)g_ui64_flips, g_aui32_x[1]);
        }
/* loads go through the cache (stores write through without waiting) */
        if ((ui32_store == NO) && (cache_miss(g_aui32_dtag, ui32_addr) == YES))
        {
            if (g_ui64_flips > g_ui64_prof_from) g_dmissprof[(ui32_addr >> 5) & 0xFFFFFu]++;
            g_ui64_dmiss++;
            g_ui64_cycles += MISS_CYCLES;
        }
    }
    else if ((ui32_addr >= SDRAM_UNCACHED) && (ui32_addr < (SDRAM_UNCACHED + SDRAM_SIZE)))
    {
        pui8_ptr = g_pui8_sdram + (ui32_addr - SDRAM_UNCACHED);
        if (ui32_store == NO) g_ui64_cycles += UNCACHED_CYCLES;
    }
    return pui8_ptr;
}

/* a trap: to the trap vector */
static void trap(uint32_t ui32_cause, uint32_t ui32_tval)
{
    g_ui32_mepc = g_ui32_pc;
    g_ui32_mcause = ui32_cause;
    g_ui32_mtval = ui32_tval;
/* MPIE = MIE, MIE off */
    g_ui32_mstatus = ((g_ui32_mstatus & MSTATUS_MIE) != 0) ? (g_ui32_mstatus | MSTATUS_MPIE) : (g_ui32_mstatus & ~MSTATUS_MPIE);
    g_ui32_mstatus &= ~MSTATUS_MIE;
    g_ui32_pc = g_ui32_mtvec;
    g_ui64_traps++;
    if ((ui32_cause == EXC_LOAD_ALIGN) || (ui32_cause == EXC_STORE_ALIGN))
    {
        if (g_misal < 5u) printf("[iss] misaligned %s at pc %08x, address %08x, flip %llu\n", (ui32_cause == EXC_LOAD_ALIGN) ? "load" : "store", g_ui32_mepc, ui32_tval, (unsigned long long)g_ui64_flips); if (g_misal < 5u) printf("[iss] s0 %08x a5 %08x\n", g_aui32_x[8], g_aui32_x[15]);
        g_misal++;
    }
}

/* a CSR read */
static uint32_t csr_read(uint32_t ui32_csr)
{
/* local variables */
    uint32_t ui32_value;

/* start values */
    ui32_value = 0;
    switch (ui32_csr)
    {
        case CSR_MSTATUS: ui32_value = g_ui32_mstatus; break;
        case CSR_MIE: ui32_value = g_ui32_mie; break;
        case CSR_MTVEC: ui32_value = g_ui32_mtvec; break;
        case CSR_MEPC: ui32_value = g_ui32_mepc; break;
        case CSR_MCAUSE: ui32_value = g_ui32_mcause; break;
        case CSR_MTVAL: ui32_value = g_ui32_mtval; break;
        case CSR_MIP: ui32_value = (g_ui32_tick_pending == YES) ? MIE_MTIE : 0; break;
        default: ui32_value = 0; break;
    }
    return ui32_value;
}

/* a CSR written */
static void csr_write(uint32_t ui32_csr, uint32_t ui32_value)
{
    switch (ui32_csr)
    {
        case CSR_MSTATUS: g_ui32_mstatus = ui32_value; break;
        case CSR_MIE: g_ui32_mie = ui32_value; break;
        case CSR_MTVEC: g_ui32_mtvec = ui32_value; break;
        case CSR_MEPC: g_ui32_mepc = ui32_value; break;
        case CSR_MCAUSE: g_ui32_mcause = ui32_value; break;
        case CSR_MTVAL: g_ui32_mtval = ui32_value; break;
        default: break;
    }
}

/* a load: YES when it trapped */
static uint32_t load(uint32_t ui32_f3, uint32_t ui32_addr, uint32_t *pui32_value)
{
/* local variables */
    uint32_t ui32_size;
    uint8_t *pui8_ptr;
    uint32_t ui32_raw;
    uint32_t ui32_trapped;

/* start values */
    ui32_size = 1u << (ui32_f3 & 3u);
    pui8_ptr = NULL;
    ui32_raw = 0;
    ui32_trapped = NO;
    if ((ui32_addr & (ui32_size - 1u)) != 0)
    {
        trap(EXC_LOAD_ALIGN, ui32_addr);
        ui32_trapped = YES;
    }
    else if ((ui32_addr >= IO_BASE) && (ui32_size == 4u))
    {
        ui32_raw = io_read(ui32_addr - IO_BASE);
    }
    else if ((ui32_addr >= BOOT_BASE) && (ui32_addr < (BOOT_BASE + BOOT_SIZE)))
    {
        memcpy(&ui32_raw, (uint8_t *)g_aui32_boot + (ui32_addr - BOOT_BASE), ui32_size);
    }
    else
    {
        pui8_ptr = data_ptr(ui32_addr, NO);
        if (pui8_ptr == NULL)
        {
            trap(EXC_LOAD_FAULT, ui32_addr);
            ui32_trapped = YES;
        }
        else
        {
            memcpy(&ui32_raw, pui8_ptr, ui32_size);
        }
    }
/* the sign or zero extension */
    if (ui32_f3 == 0u)
    {
        ui32_raw = (uint32_t)(int32_t)(int8_t)ui32_raw;
    }
    else if (ui32_f3 == 1u)
    {
        ui32_raw = (uint32_t)(int32_t)(int16_t)ui32_raw;
    }
    *pui32_value = ui32_raw;
    return ui32_trapped;
}

/* a store */
static void store(uint32_t ui32_f3, uint32_t ui32_addr, uint32_t ui32_value)
{
/* local variables */
    uint32_t ui32_size;
    uint8_t *pui8_ptr;

/* start values */
    ui32_size = 1u << (ui32_f3 & 3u);
    pui8_ptr = NULL;
    if ((ui32_addr & (ui32_size - 1u)) != 0)
    {
        trap(EXC_STORE_ALIGN, ui32_addr);
    }
    else if ((ui32_addr >= IO_BASE) && (ui32_size == 4u))
    {
        io_write(ui32_addr - IO_BASE, ui32_value);
        g_ui32_pc += 4u;
    }
    else
    {
        pui8_ptr = data_ptr(ui32_addr, YES);
        if (pui8_ptr == NULL)
        {
            trap(EXC_STORE_FAULT, ui32_addr);
        }
        else
        {
            memcpy(pui8_ptr, &ui32_value, ui32_size);
            g_ui32_pc += 4u;
        }
    }
}

/* the M extension and the register-register ALU */
static uint32_t alu_reg(uint32_t ui32_f3, uint32_t ui32_f7, uint32_t ui32_a, uint32_t ui32_b)
{
/* local variables */
    uint32_t ui32_r;
    int32_t i32_a;
    int32_t i32_b;

/* start values */
    ui32_r = 0;
    i32_a = (int32_t)ui32_a;
    i32_b = (int32_t)ui32_b;
    if (ui32_f7 == F7_MULDIV)
    {
        switch (ui32_f3)
        {
            case 0: ui32_r = ui32_a * ui32_b; break;
            case 1: ui32_r = (uint32_t)(((int64_t)i32_a * (int64_t)i32_b) >> 32); break;
            case 2: ui32_r = (uint32_t)(((int64_t)i32_a * (int64_t)(uint64_t)ui32_b) >> 32); break;
            case 3: ui32_r = (uint32_t)(((uint64_t)ui32_a * (uint64_t)ui32_b) >> 32); break;
            case 4: ui32_r = (ui32_b == 0) ? 0xFFFFFFFFu : (((i32_a == INT32_MIN) && (i32_b == -1)) ? ui32_a : (uint32_t)(i32_a / i32_b)); g_ui64_cycles += DIV_CYCLES; break;
            case 5: ui32_r = (ui32_b == 0) ? 0xFFFFFFFFu : (ui32_a / ui32_b); g_ui64_cycles += DIV_CYCLES; break;
            case 6: ui32_r = (ui32_b == 0) ? ui32_a : (((i32_a == INT32_MIN) && (i32_b == -1)) ? 0 : (uint32_t)(i32_a % i32_b)); g_ui64_cycles += DIV_CYCLES; break;
            default: ui32_r = (ui32_b == 0) ? ui32_a : (ui32_a % ui32_b); g_ui64_cycles += DIV_CYCLES; break;
        }
    }
    else
    {
        switch (ui32_f3)
        {
            case 0: ui32_r = (ui32_f7 == F7_ALT) ? (ui32_a - ui32_b) : (ui32_a + ui32_b); break;
            case 1: ui32_r = ui32_a << (ui32_b & SHAMT_MASK); break;
            case 2: ui32_r = (i32_a < i32_b) ? 1u : 0; break;
            case 3: ui32_r = (ui32_a < ui32_b) ? 1u : 0; break;
            case 4: ui32_r = ui32_a ^ ui32_b; break;
            case 5: ui32_r = (ui32_f7 == F7_ALT) ? (uint32_t)(i32_a >> (ui32_b & SHAMT_MASK)) : (ui32_a >> (ui32_b & SHAMT_MASK)); break;
            case 6: ui32_r = ui32_a | ui32_b; break;
            default: ui32_r = ui32_a & ui32_b; break;
        }
    }
    return ui32_r;
}


/* ---- RV32F: the float registers (bits), conversions ---- */
static uint32_t g_f[32];
static float fget(uint32_t r) { float v; memcpy(&v, &g_f[r], 4); return v; }
static void fset(uint32_t r, float v) { memcpy(&g_f[r], &v, 4); }
static double rnd(double v, uint32_t rm)
{
    switch (rm) { case 1: return trunc(v); case 2: return floor(v); case 3: return ceil(v); case 4: return round(v); default: return nearbyint(v); }
}
static uint32_t to_i32(float f, uint32_t rm, int uns)
{
    double v = rnd((double)f, rm);
    if (isnan(f)) return uns ? 0xFFFFFFFFu : 0x7FFFFFFFu;
    if (uns) { if (v < 0) return 0; if (v > 4294967295.0) return 0xFFFFFFFFu; return (uint32_t)v; }
    if (v < -2147483648.0) return 0x80000000u; if (v > 2147483647.0) return 0x7FFFFFFFu; return (uint32_t)(int32_t)v;
}
static uint32_t fclass(float f)
{
    uint32_t b; memcpy(&b, &f, 4);
    int neg = b >> 31;
    if (isinf(f)) return neg ? 1u : 128u;
    if (isnan(f)) return (b & 0x400000u) ? 512u : 256u;
    if (f == 0) return neg ? 8u : 16u;
    if (fpclassify(f) == FP_SUBNORMAL) return neg ? 4u : 32u;
    return neg ? 2u : 64u;
}
/* one F instruction: YES when it was one */
static uint32_t fp_step(uint32_t ui32_insn, uint32_t ui32_op, uint32_t ui32_a)
{
    uint32_t rd = (ui32_insn >> 7) & 31u, rs1 = (ui32_insn >> 15) & 31u, rs2 = (ui32_insn >> 20) & 31u, rs3 = ui32_insn >> 27;
    uint32_t f3 = (ui32_insn >> 12) & 7u, f7 = ui32_insn >> 25, v = 0, done = YES;
    int32_t imm;
    float a = fget(rs1), b = fget(rs2), c = fget(rs3);
    g_fp_ops++;
    switch (ui32_op)
    {
        case 0x07u:
            imm = (int32_t)ui32_insn >> 20;
            if (load(2u, ui32_a + (uint32_t)imm, &v) == NO) { g_f[rd] = v; g_ui32_pc += 4u; }
            return YES;
        case 0x27u:
            imm = (int32_t)(((ui32_insn >> 25) << 5) | ((ui32_insn >> 7) & 31u));
            imm = (imm << 20) >> 20;
            store(2u, ui32_a + (uint32_t)imm, g_f[rs2]);
            return YES;
        case 0x43u: fset(rd, fmaf(a, b, c)); g_ui64_cycles += 3; break;
        case 0x47u: fset(rd, fmaf(a, b, -c)); g_ui64_cycles += 3; break;
        case 0x4Bu: fset(rd, fmaf(-a, b, c)); g_ui64_cycles += 3; break;
        case 0x4Fu: fset(rd, fmaf(-a, b, -c)); g_ui64_cycles += 3; break;
        default:
            switch (f7)
            {
                case 0x00u: fset(rd, a + b); g_ui64_cycles += 2; break;
                case 0x04u: fset(rd, a - b); g_ui64_cycles += 2; break;
                case 0x08u: fset(rd, a * b); g_ui64_cycles += 2; break;
                case 0x0Cu: fset(rd, a / b); g_ui64_cycles += 26; g_fdiv++; break;
                case 0x2Cu: fset(rd, sqrtf(a)); g_ui64_cycles += 26; g_fdiv++; break;
                case 0x10u:
                    v = g_f[rs1] & 0x7FFFFFFFu;
                    if (f3 == 0) v |= g_f[rs2] & 0x80000000u; else if (f3 == 1) v |= ~g_f[rs2] & 0x80000000u; else v |= (g_f[rs1] ^ g_f[rs2]) & 0x80000000u;
                    g_f[rd] = v; break;
                case 0x14u: fset(rd, (f3 == 0) ? fminf(a, b) : fmaxf(a, b)); break;
                case 0x60u: g_aui32_x[rd] = to_i32(a, (f3 == 7) ? 0 : f3, rs2 & 1); break;
                case 0x70u: g_aui32_x[rd] = (f3 == 0) ? g_f[rs1] : fclass(a); break;
                case 0x50u: g_aui32_x[rd] = (f3 == 2) ? (a == b) : (f3 == 1) ? (a < b) : (a <= b); break;
                case 0x68u: fset(rd, (rs2 & 1) ? (float)ui32_a : (float)(int32_t)ui32_a); break;
                case 0x78u: g_f[rd] = ui32_a; break;
                default: done = NO; break;
            }
            break;
    }
    if (done == YES) g_ui32_pc += 4u;
    return done;
}
/* one instruction (or an interrupt) */
static void step(void)
{
/* local variables */
    uint32_t ui32_insn;
    uint32_t ui32_op;
    uint32_t ui32_rd;
    uint32_t ui32_f3;
    uint32_t ui32_a;
    uint32_t ui32_b;
    int32_t i32_imm;
    uint32_t ui32_value;
    uint32_t ui32_taken;
    uint32_t ui32_csr;

/* start values */
    ui32_insn = 0;
    ui32_value = 0;
    ui32_taken = NO;
    ui32_csr = 0;
/* the tick interrupt */
    if (((g_ui32_mstatus & MSTATUS_MIE) != 0) && ((g_ui32_mie & MIE_MTIE) != 0) && (g_ui32_tick_pending == YES))
    {
        trap(CAUSE_TIMER, 0);
    }
/* the instruction: from the boot ROM or the SDRAM (through the instruction cache) */
    if ((g_ui32_pc >= BOOT_BASE) && (g_ui32_pc < (BOOT_BASE + BOOT_SIZE)))
    {
        ui32_insn = g_aui32_boot[(g_ui32_pc - BOOT_BASE) / 4u];
    }
    else if (g_ui32_pc < SDRAM_SIZE)
    {
        memcpy(&ui32_insn, g_pui8_sdram + g_ui32_pc, 4u);
        if (cache_miss(g_aui32_itag, g_ui32_pc) == YES)
        {
            if ((g_ui32_pc < 0x100000u) && (g_ui64_flips > g_ui64_prof_from)) g_imissprof[g_ui32_pc >> 2]++;
            g_ui64_imiss++;
            g_ui64_cycles += MISS_CYCLES;
        }
    }
    else
    {
        fprintf(stderr, "[iss] fetch from %08X\n", (unsigned)g_ui32_pc);
        stats();
        exit(1);
    }
    g_ui64_instr++;
    g_ui64_cycles++;
    ui32_op = ui32_insn & OPC_MASK;
    ui32_rd = (ui32_insn >> RD_SHIFT) & REG_MASK;
    ui32_f3 = (ui32_insn >> F3_SHIFT) & F3_MASK;
    ui32_a = g_aui32_x[(ui32_insn >> RS1_SHIFT) & REG_MASK];
    ui32_b = g_aui32_x[(ui32_insn >> RS2_SHIFT) & REG_MASK];
    i32_imm = (int32_t)ui32_insn >> IMM_I_SHIFT;
    switch (ui32_op)
    {
        case OP_LUI: g_aui32_x[ui32_rd] = ui32_insn & UPPER_MASK; g_ui32_pc += 4u; break;
        case OP_AUIPC: g_aui32_x[ui32_rd] = g_ui32_pc + (ui32_insn & UPPER_MASK); g_ui32_pc += 4u; break;
        case OP_JAL:
            i32_imm = (int32_t)(((ui32_insn >> 31) << 20) | (((ui32_insn >> 12) & 0xFFu) << 12) | (((ui32_insn >> 20) & 1u) << 11) |
                                (((ui32_insn >> 21) & 0x3FFu) << 1));
            i32_imm = (i32_imm << 11) >> 11;
            g_aui32_x[ui32_rd] = g_ui32_pc + 4u;
            g_ui32_pc += (uint32_t)i32_imm;
            g_ui64_cycles += BRANCH_CYCLES;
            break;
        case OP_JALR:
            ui32_value = (ui32_a + (uint32_t)i32_imm) & ~1u;
            g_aui32_x[ui32_rd] = g_ui32_pc + 4u;
            g_ui32_pc = ui32_value;
            g_ui64_cycles += BRANCH_CYCLES;
            break;
        case OP_BRANCH:
            i32_imm = (int32_t)(((ui32_insn >> 31) << 12) | (((ui32_insn >> 7) & 1u) << 11) | (((ui32_insn >> 25) & 0x3Fu) << 5) |
                                (((ui32_insn >> 8) & 0xFu) << 1));
            i32_imm = (i32_imm << 19) >> 19;
            switch (ui32_f3)
            {
                case 0: ui32_taken = (ui32_a == ui32_b) ? YES : NO; break;
                case 1: ui32_taken = (ui32_a != ui32_b) ? YES : NO; break;
                case 4: ui32_taken = ((int32_t)ui32_a < (int32_t)ui32_b) ? YES : NO; break;
                case 5: ui32_taken = ((int32_t)ui32_a >= (int32_t)ui32_b) ? YES : NO; break;
                case 6: ui32_taken = (ui32_a < ui32_b) ? YES : NO; break;
                default: ui32_taken = (ui32_a >= ui32_b) ? YES : NO; break;
            }
/* static prediction: backward taken, forward not; a wrong guess costs */
            if ((ui32_taken == YES) != (i32_imm < 0))
            {
                g_ui64_cycles += BRANCH_CYCLES;
            }
            g_ui32_pc = (ui32_taken == YES) ? (g_ui32_pc + (uint32_t)i32_imm) : (g_ui32_pc + 4u);
            break;
        case OP_LOAD:
            if (load(ui32_f3, ui32_a + (uint32_t)i32_imm, &ui32_value) == NO)
            {
                g_aui32_x[ui32_rd] = ui32_value;
                g_ui32_pc += 4u;
            }
            break;
        case OP_STORE:
            i32_imm = (int32_t)(((ui32_insn >> 25) << 5) | ((ui32_insn >> 7) & REG_MASK));
            i32_imm = (i32_imm << 20) >> 20;
            store(ui32_f3, ui32_a + (uint32_t)i32_imm, ui32_b);
            break;
        case OP_IMM:
            if (ui32_f3 == 1u)
            {
                ui32_value = ui32_a << (ui32_insn >> RS2_SHIFT & SHAMT_MASK);
            }
            else if (ui32_f3 == 5u)
            {
                ui32_value = (((ui32_insn >> F7_SHIFT) & F7_MASK) == F7_ALT) ? (uint32_t)((int32_t)ui32_a >> ((ui32_insn >> RS2_SHIFT) & SHAMT_MASK))
                                                                             : (ui32_a >> ((ui32_insn >> RS2_SHIFT) & SHAMT_MASK));
            }
            else
            {
                ui32_value = alu_reg(ui32_f3, 0, ui32_a, (uint32_t)i32_imm);
            }
            g_aui32_x[ui32_rd] = ui32_value;
            g_ui32_pc += 4u;
            break;
        case OP_REG:
            g_aui32_x[ui32_rd] = alu_reg(ui32_f3, (ui32_insn >> F7_SHIFT) & F7_MASK, ui32_a, ui32_b);
            g_ui32_pc += 4u;
            break;
        case OP_FENCE: g_ui32_pc += 4u; break;
        case OP_SYSTEM:
            if (ui32_insn == SYS_MRET)
            {
                g_ui32_mstatus = ((g_ui32_mstatus & MSTATUS_MPIE) != 0) ? (g_ui32_mstatus | MSTATUS_MIE) : (g_ui32_mstatus & ~MSTATUS_MIE);
                g_ui32_mstatus |= MSTATUS_MPIE;
                g_ui32_pc = g_ui32_mepc;
            }
            else if (ui32_insn == SYS_WFI)
            {
                g_ui32_pc += 4u;
            }
            else if (ui32_insn == SYS_ECALL)
            {
                trap(EXC_ECALL, 0);
            }
            else if (ui32_insn == SYS_EBREAK)
            {
                trap(EXC_BREAK, 0);
            }
            else
            {
/* CSRRW / S / C and their immediate forms */
                ui32_csr = ui32_insn >> RS2_SHIFT;
                ui32_value = csr_read(ui32_csr);
                ui32_b = ((ui32_f3 & 4u) != 0) ? ((ui32_insn >> RS1_SHIFT) & REG_MASK) : ui32_a;
                if ((ui32_f3 & 3u) == 1u)
                {
                    csr_write(ui32_csr, ui32_b);
                }
                else if ((ui32_f3 & 3u) == 2u)
                {
                    csr_write(ui32_csr, ui32_value | ui32_b);
                }
                else
                {
                    csr_write(ui32_csr, ui32_value & ~ui32_b);
                }
                g_aui32_x[ui32_rd] = ui32_value;
                g_ui32_pc += 4u;
            }
            break;
        case 0x07u: case 0x27u: case 0x43u: case 0x47u: case 0x4Bu: case 0x4Fu: case 0x53u:
            if (fp_step(ui32_insn, ui32_op, ui32_a) == NO) { trap(EXC_ILLEGAL, ui32_insn); }
            break;
        default: trap(EXC_ILLEGAL, ui32_insn); break;
    }
    g_aui32_x[0] = 0;
}

/* the CPU from its reset: the boot ROM, caches empty */
static void cpu_reset(void)
{
    memset(g_aui32_x, 0, sizeof(g_aui32_x));
    memset(g_aui32_itag, 0, sizeof(g_aui32_itag));
    memset(g_aui32_dtag, 0, sizeof(g_aui32_dtag));
    g_ui32_pc = getenv("ISS_PROG") ? 0u : BOOT_BASE;
    g_ui32_mstatus = 0;
    g_ui32_mie = 0;
    g_ui32_tick_on = NO;
    g_ui32_tick_pending = NO;
    g_ui32_restart = NO;
}

/* the script */
static void read_script(const char *pc_name)
{
/* local variables */
    FILE *ps_file;
    char ac_line[LINE_LEN];
    unsigned long long ui64_ms;
    event_t *ps_ev;

/* start values */
    ps_file = fopen(pc_name, "r");
    ui64_ms = 0;
    ps_ev = NULL;
    while ((ps_file != NULL) && (fgets(ac_line, sizeof(ac_line), ps_file) != NULL) && (g_ui32_events < MAX_EVENTS))
    {
        ps_ev = &g_as_event[g_ui32_events];
        ps_ev->ac_arg[0] = '\0';
        if ((ac_line[0] != '#') && (sscanf(ac_line, "%llu %255s %255s", &ui64_ms, ps_ev->ac_cmd, ps_ev->ac_arg) >= 2))
        {
            ps_ev->ui64_ms = ui64_ms;
            g_ui32_events++;
        }
    }
    if (ps_file != NULL)
    {
        fclose(ps_file);
    }
}

/* the WAV header (its sizes are fixed at the end) */
static void wav_header(uint32_t ui32_samples)
{
/* local variables */
    uint32_t ui32_bytes;
    uint8_t aui8_h[WAV_HEADER];

/* start values */
    ui32_bytes = ui32_samples * 2u;
    memcpy(aui8_h, "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0\0\0\0\0\0\0\0\0\x02\0\x10\0data\0\0\0\0", WAV_HEADER);
    aui8_h[4] = (uint8_t)(ui32_bytes + 36u);
    aui8_h[5] = (uint8_t)((ui32_bytes + 36u) >> 8);
    aui8_h[6] = (uint8_t)((ui32_bytes + 36u) >> 16);
    aui8_h[7] = (uint8_t)((ui32_bytes + 36u) >> 24);
    aui8_h[24] = (uint8_t)SFX_RATE;
    aui8_h[25] = (uint8_t)(SFX_RATE >> 8);
    aui8_h[28] = (uint8_t)(SFX_RATE * 2);
    aui8_h[29] = (uint8_t)((SFX_RATE * 2) >> 8);
    aui8_h[40] = (uint8_t)ui32_bytes;
    aui8_h[41] = (uint8_t)(ui32_bytes >> 8);
    aui8_h[42] = (uint8_t)(ui32_bytes >> 16);
    aui8_h[43] = (uint8_t)(ui32_bytes >> 24);
    fseek(g_ps_wav, 0, SEEK_SET);
    fwrite(aui8_h, 1, WAV_HEADER, g_ps_wav);
}

/* the simulator */
int main(int argc, char **argv)
{
/* local variables */
    uint8_t *pui8_wad;
    uint32_t ui32_len;
    uint32_t ui32_index;
    uint64_t ui64_limit_us;
    uint32_t ui32_next_ev;
    char ac_path[NAME_LEN];
    const char *pc_base;
    FILE *ps_hex;
    unsigned int ui32_word;
    uint32_t ui32_done;
    event_t *ps_ev;

/* start values */
    pui8_wad = NULL;
    ui32_len = 0;
    ui32_index = 0;
    ui64_limit_us = 0;
    ui32_next_ev = 0;
    pc_base = NULL;
    ps_hex = NULL;
    ui32_word = 0;
    ui32_done = NO;
    ps_ev = NULL;
    if (argc < 7)
    {
        fprintf(stderr, "ldoom_iss BOOT.HEX FLASH.BIN WAD CARD_DIR SCRIPT OUT_DIR [max_seconds]\n");
        ui32_done = YES;
    }
    else
    {
        if (getenv("ISS_MHZ")) CPU_HZ = strtoull(getenv("ISS_MHZ"), NULL, 10) * 1000000ull;
        if (getenv("ISS_CACHE_KB")) CACHE_LINES = (unsigned)(atoi(getenv("ISS_CACHE_KB")) * 1024 / 32);
        g_pc_card = argv[4];
        g_pc_out = argv[6];
        ui64_limit_us = (argc > 7) ? (uint64_t)(atof(argv[7]) * (double)US_PER_S) : (US_PER_S * 60u);
        g_pui8_sdram = (uint8_t *)calloc(SDRAM_SIZE, 1);
        g_pui8_flash = (uint8_t *)malloc(FLASH_SIZE);
        memset(g_pui8_flash, BYTE_MASK, FLASH_SIZE);
/* the boot ROM's words */
        ps_hex = fopen(argv[1], "r");
        for (ui32_index = 0; (ps_hex != NULL) && (ui32_index < BOOT_WORDS) && (fscanf(ps_hex, "%x", &ui32_word) == 1); ui32_index++)
        {
            g_aui32_boot[ui32_index] = ui32_word;
        }
        if (ps_hex != NULL)
        {
            fclose(ps_hex);
        }
/* the flash image */
        pui8_wad = read_file(argv[2], &ui32_len);
        if (pui8_wad != NULL)
        {
            memcpy(g_pui8_flash, pui8_wad, (ui32_len < FLASH_SIZE) ? ui32_len : FLASH_SIZE);
            free(pui8_wad);
        }
/* the CPU runs (the ESP32 found the game's folder) */
        g_ui32_mctl = MCTL_RUN;
        if (getenv("ISS_PROF_FROM")) g_ui64_prof_from = (uint64_t)atoll(getenv("ISS_PROF_FROM"));
        if (getenv("ISS_PROG"))
        {
            uint8_t *p = read_file(getenv("ISS_PROG"), &ui32_len);
            memcpy(g_pui8_sdram, p, ui32_len);
            free(p);
        }
        read_script(argv[5]);
        snprintf(ac_path, sizeof(ac_path), "%s/sound.wav", g_pc_out);
        g_ps_wav = fopen(ac_path, "wb+");
        wav_header(0);
        snprintf(ac_path, sizeof(ac_path), "%s/opl.bin", g_pc_out);
        g_ps_opl = fopen(ac_path, "wb");
        cpu_reset();
        if (getenv("ISS_PCTRACE") != NULL) g_ps_pctrace = fopen(getenv("ISS_PCTRACE"), "wb");
        g_ui64_next_frame = US_PER_S / FRAME_HZ;
        g_ui64_next_tick = TICK_PERIOD_US;
    }
/* run: instructions, the frame and tick times, the script */
    while (ui32_done == NO)
    {
        uint64_t c0 = g_ui64_cycles; uint32_t pc0 = g_ui32_pc;
        step();
        if ((pc0 < 0x100000u) && (g_ui64_flips > g_ui64_prof_from))
        {
            g_prof[pc0 >> 2] += g_ui64_cycles - c0;
            if ((g_ps_pctrace != NULL) && ((g_ui64_instr & 255u) == 0u)) fwrite(&pc0, 4, 1, g_ps_pctrace);
        }
        if (g_ui32_restart == YES)
        {
            printf("[iss] %.3f s: restart\n", (double)now_us() / US_PER_S);
            cpu_reset();
        }
        if (now_us() >= g_ui64_next_frame)
        {
            g_ui64_next_frame += US_PER_S / FRAME_HZ;
            g_ui32_frames++;
            if (g_ui32_vpending == YES)
            {
                g_ui32_vbase = g_ui32_vnext;
                g_ui32_vpending = NO;
            }
        }
        if (now_us() >= g_ui64_next_tick)
        {
            g_ui64_next_tick += TICK_PERIOD_US;
            if (g_ui32_tick_on == YES)
            {
                g_ui32_tick_pending = YES;
            }
        }
        while ((ui32_next_ev < g_ui32_events) && ((now_us() / MS_PER_S) >= g_as_event[ui32_next_ev].ui64_ms))
        {
            ps_ev = &g_as_event[ui32_next_ev];
            ui32_next_ev++;
            if (strcmp(ps_ev->ac_cmd, "keys") == 0)
            {
                g_ui32_keys = (uint32_t)strtoul(ps_ev->ac_arg, NULL, 16);
            }
            else if (strcmp(ps_ev->ac_cmd, "pads") == 0)
            {
                g_ui32_pads = (uint32_t)strtoul(ps_ev->ac_arg, NULL, 16);
            }
            else if (strcmp(ps_ev->ac_cmd, "joys") == 0)
            {
                g_ui32_joys = (uint32_t)strtoul(ps_ev->ac_arg, NULL, 16);
            }
            else if (strcmp(ps_ev->ac_cmd, "shot") == 0)
            {
                shot(ps_ev->ac_arg);
            }
            else if (strcmp(ps_ev->ac_cmd, "stats") == 0)
            {
                stats();
            }
            else if (strcmp(ps_ev->ac_cmd, "quit") == 0)
            {
                ui32_done = YES;
            }
        }
        if (now_us() >= ui64_limit_us)
        {
            ui32_done = YES;
        }
    }
    {
        FILE *pf = fopen("prof.bin", "wb");
        if (pf) { fwrite(g_prof, sizeof g_prof, 1, pf); fclose(pf); }
        pf = fopen("imiss.bin", "wb");
        if (pf) { fwrite(g_imissprof, sizeof g_imissprof, 1, pf); fclose(pf); }
        if (g_ps_pctrace != NULL) fclose(g_ps_pctrace);
        pf = fopen("dmiss.bin", "wb");
        if (pf) { fwrite(g_dmissprof, sizeof g_dmissprof, 1, pf); fclose(pf); }
    }
    if (g_ps_wav != NULL)
    {
        stats();
        wav_header(g_ui32_wav_samples);
        fclose(g_ps_wav);
        fclose(g_ps_opl);
    }
    return 0;
}
