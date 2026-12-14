/* lduke_iss.c -- LDuke: instruction set simulator of the whole machine (PC test tool) */
/* */
/* Runs the real boot ROM (rtl/dk_boot.hex) and the real program (from a flash image with the */
/* machine's ROM area, as the menu installs it) on an RV32IMF model of the VexRiscv with the */
/* machine's registers (sw/common/lduke_hw.h): flash SPI, video (frame buffer switch at 60 Hz, */
/* palette), sound FIFO (written to a .wav), OPL writes (logged), the ESP32 mailbox (files in a */
/* PC folder, as the card's folder DUKE3D), keys / pads / joysticks from a script, the drawing unit */
/* (rtl/dk_accel.v: its commands done at once, or with ISS_DEFER set kept in a queue of the FIFO's depth */
/* until it is full or the CPU waits for the unit, so the CPU runs ahead as on the FPGA). */
/* */
/* Time: the CPU is counted in estimated cycles at 66 MHz: one per instruction, plus cache misses */
/* (8 KB direct-mapped instruction and data caches with 32-byte lines, as the VexRiscv), division, */
/* float operations, taken branches and uncached loads. The drawing unit runs beside the CPU (its own */
/* time: clocks per pixel, line fills of its two caches); the CPU waits for it when it reads its busy */
/* bit and when its FIFO is full. The estimate gives the game's frame rate on the machine. */
/* */
/* lduke_iss BOOT.HEX FLASH.BIN CARD_DIR SCRIPT OUT_DIR [max_seconds] */
/* script lines: <ms> keys|pads|joys <hex> | <ms> shot <name> | <ms> stats | <ms> quit */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
/* the machine's map */
#include <sys/stat.h>
#include <dirent.h>
#include <math.h>
#include "../../sw/common/lduke_hw.h"
/* the drawing unit's model */
#include "../model/dk_accel_model.h"

/* the CPU's clock; the video's frame rate */
#define CPU_HZ 66000000ull
#define FRAME_HZ 60ull
#define US_PER_S 1000000ull
#define MS_PER_S 1000ull
/* estimated extra cycles: a cache line refill, a division, a taken branch, an uncached access */
#define MISS_CYCLES 16ull
/* the profile: cycles per instruction word of the first 4 MB (the program's code); the trace: every n-th */
/* instruction's address (sw/mk_hot.py: which functions run close together) */
#define PROF_WORDS 0x100000u
#define TRACE_EVERY 256u
#define DIV_CYCLES 33ull
#define BRANCH_CYCLES 2ull
#define UNCACHED_CYCLES 10ull
/* caches: lines of 32 bytes, 256 lines */
#define LINE_SHIFT 5u
#define CACHE_LINES 256u
/* a register access, float operations (estimated cycles) */
#define IO_CYCLES 3ull
#define FMA_CYCLES 3ull
#define FADD_CYCLES 2ull
#define FDIV_CYCLES 26ull
/* the float opcodes */
#define OP_FLW 0x07u
#define OP_FSW 0x27u
#define OP_FMADD 0x43u
#define OP_FMSUB 0x47u
#define OP_FNMSUB 0x4Bu
#define OP_FNMADD 0x4Fu
#define OP_FP 0x53u
/* the drawing unit's FIFO depth */
#define ACC_QUEUE 256u
/* the order check's kinds of problem (unit over a newer CPU store, unit over a byte the CPU read already, a */
/* stale cached load), the reports printed per kind */
#define CHECK_KINDS 3u
#define CHK_OVER_STORE 0u
#define CHK_AFTER_READ 1u
#define CHK_STALE 2u
#define CHECK_REPORTS 10u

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
static uint32_t g_aui32_itag[CACHE_LINES];
static uint32_t g_aui32_dtag[CACHE_LINES];
static uint64_t g_ui64_imiss = 0;
static uint64_t g_ui64_dmiss = 0;
static uint64_t g_ui64_traps = 0;
/* the float registers (bits); float operations */
static uint32_t g_aui32_f[REGS];
static uint64_t g_ui64_fp_ops = 0;
/* the drawing unit: its parameters, the deferred queue (high, low words), its two caches' tags, the */
/* completion time of the last ACC_QUEUE commands (a full FIFO stops the CPU) */
static uint32_t g_aui32_dq_hi[ACC_QUEUE];
static uint32_t g_aui32_dq_lo[ACC_QUEUE];
static uint64_t g_aui64_acc_done[ACC_QUEUE];
static uint32_t g_ui32_dq_n = 0;
static uint32_t g_ui32_dq_r = 0;
static uint32_t g_ui32_acc_lo = 0;
static uint32_t g_ui32_acc_pushed = 0;
static uint32_t g_ui32_defer = NO;
/* the time the unit is idle (cycles), its busy cycles, pixels, line fills, the CPU's waits for it */
static uint64_t g_ui64_acc_free = 0;
static uint64_t g_ui64_acc_busy = 0;
/* the unit's model */
static acc_model_t g_s_acc;
/* ISS_CHECK, the order check: sequence numbers of each byte's last CPU store (and its program counter), last */
/* CPU load and last unit write; when each data cache line was filled; the sequence; the sequence of the command */
/* being done (when it was pushed); the queued commands' sequences; problems found, reported */
static uint32_t *g_pui32_cpu_w = NULL;
static uint32_t *g_pui32_cpu_w_pc = NULL;
static uint32_t *g_pui32_cpu_r = NULL;
static uint32_t *g_pui32_unit_w = NULL;
static uint32_t g_aui32_dfill[CACHE_LINES];
static uint32_t g_aui32_dq_seq[ACC_QUEUE];
static uint32_t g_ui32_seq = 0;
static uint32_t g_ui32_exec_seq = 0;
static uint64_t g_aui64_check[CHECK_KINDS];
static uint64_t g_ui64_acc_wait = 0;
/* the profile (script: profon, profsave NAME): on / off, cycles per instruction word; the trace (OUT_DIR/pctrace.bin */
/* meanwhile) and its count */
static uint32_t g_ui32_prof_on = 0;
static FILE *g_ps_pctrace = NULL;
static uint32_t g_ui32_trace_n = 0;
static uint64_t g_aui64_prof[PROF_WORDS];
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
/* the file service: reads and bytes read */
static uint64_t g_ui64_mbox_reads = 0;
static uint64_t g_ui64_mbox_bytes = 0;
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

/* the ESP32's side of the mailbox: one request done at once (READ_AT, WRITE, DELETE, LIST) */
static void mailbox(void)
{
/* local variables */
    uint32_t *pui32_box;
    char ac_name[MBOX_NAME_MAX + 1u];
    char ac_path[NAME_LEN];
    char ac_full[NAME_LEN];
    uint32_t ui32_op;
    uint32_t ui32_max;
    uint32_t ui32_arg;
    uint32_t ui32_len;
    uint32_t ui32_n;
    uint32_t ui32_index;
    FILE *ps_file;
    DIR *ps_dir;
    struct dirent *ps_ent;
    struct stat s_st;

/* start values */
    pui32_box = (uint32_t *)(g_pui8_sdram + MBOX_BASE);
    memcpy(ac_name, g_pui8_sdram + MBOX_BASE + MBOX_NAME, MBOX_NAME_MAX);
    ac_name[MBOX_NAME_MAX] = '\0';
    card_path(ac_name, ac_path);
    ui32_op = pui32_box[MBOX_OP / 4u];
    ui32_max = pui32_box[MBOX_LEN / 4u];
    ui32_arg = pui32_box[MBOX_ARG / 4u];
    ui32_len = 0;
    ui32_n = 0;
    ui32_index = 0;
    ps_file = NULL;
    ps_dir = NULL;
    ps_ent = NULL;
    pui32_box[MBOX_RESULT / 4u] = (uint32_t)MBOX_EIO;
/* read at an offset: up to MBOX_LEN bytes; the file's size back in MBOX_ARG */
    if (ui32_op == MBOX_OP_READ_AT)
    {
        ps_file = fopen(ac_path, "rb");
        if (ps_file == NULL)
        {
            pui32_box[MBOX_RESULT / 4u] = (uint32_t)MBOX_ENOFILE;
        }
        else
        {
            fseek(ps_file, 0, SEEK_END);
            ui32_len = (uint32_t)ftell(ps_file);
            fseek(ps_file, (long)ui32_arg, SEEK_SET);
            if (ui32_max > XFER_MAX)
            {
                ui32_max = XFER_MAX;
            }
            pui32_box[MBOX_LEN / 4u] = (uint32_t)fread(g_pui8_sdram + XFER_BASE, 1, ui32_max, ps_file);
            pui32_box[MBOX_ARG / 4u] = ui32_len;
            pui32_box[MBOX_RESULT / 4u] = MBOX_OK;
            fclose(ps_file);
            g_ui64_mbox_bytes += pui32_box[MBOX_LEN / 4u];
            g_ui64_mbox_reads++;
        }
    }
/* write a whole file */
    else if (ui32_op == MBOX_OP_WRITE)
    {
        ps_file = fopen(ac_path, "wb");
        if (ps_file != NULL)
        {
            fwrite(g_pui8_sdram + XFER_BASE, 1, ui32_max, ps_file);
            fclose(ps_file);
            pui32_box[MBOX_RESULT / 4u] = MBOX_OK;
        }
        printf("[iss] mailbox write %s (%u bytes): %d\n", ac_name, (unsigned)ui32_max, (int)pui32_box[MBOX_RESULT / 4u]);
    }
/* delete a file */
    else if (ui32_op == MBOX_OP_DELETE)
    {
        remove(ac_path);
        pui32_box[MBOX_RESULT / 4u] = MBOX_OK;
    }
/* the folder's n-th file: its name, upper case */
    else if (ui32_op == MBOX_OP_LIST)
    {
        pui32_box[MBOX_RESULT / 4u] = (uint32_t)MBOX_ENOFILE;
        ps_dir = opendir(g_pc_card);
        while ((ps_dir != NULL) && (pui32_box[MBOX_RESULT / 4u] != MBOX_OK) && ((ps_ent = readdir(ps_dir)) != NULL))
        {
            snprintf(ac_full, sizeof(ac_full), "%s/%s", g_pc_card, ps_ent->d_name);
            if ((stat(ac_full, &s_st) == 0) && S_ISREG(s_st.st_mode))
            {
                if (ui32_n == ui32_arg)
                {
                    for (ui32_index = 0; (ui32_index < (MBOX_NAME_MAX - 1u)) && (ps_ent->d_name[ui32_index] != '\0'); ui32_index++)
                    {
                        g_pui8_sdram[XFER_BASE + ui32_index] = (uint8_t)toupper((unsigned char)ps_ent->d_name[ui32_index]);
                    }
                    g_pui8_sdram[XFER_BASE + ui32_index] = 0;
                    pui32_box[MBOX_RESULT / 4u] = MBOX_OK;
                }
                ui32_n++;
            }
        }
        if (ps_dir != NULL)
        {
            closedir(ps_dir);
        }
    }
    else
    {
/* an unknown request */
        printf("[iss] mailbox: unknown request %u\n", (unsigned)ui32_op);
    }
    g_ui32_mbox = NO;
}

/* the frame shown, as a PPM picture */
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
        fprintf(ps_file, "P6\n%d %d\n255\n", SCR_W, SCR_H);
        for (ui32_index = 0; ui32_index < SCR_BYTES; ui32_index++)
        {
            ui32_rgb = g_aui32_pal[g_pui8_sdram[g_ui32_vbase + ui32_index]];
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
           "misaligned traps %llu, flips %llu, OPL writes %llu, sound samples %u (lost %llu), file reads %llu (%llu bytes), pc %08X ra %08X; "
           "float ops %llu; unit: busy %llu cycles, %llu pixels, %llu fills, CPU waited %llu cycles; check: %llu / %llu / %llu\n",
           (double)now_us() / US_PER_S, (unsigned long long)g_ui64_instr, (unsigned long long)g_ui64_cycles,
           (double)g_ui64_cycles / (double)(g_ui64_instr + 1u), (unsigned long long)g_ui64_imiss,
           (unsigned long long)g_ui64_dmiss, (unsigned long long)g_ui64_traps, (unsigned long long)g_ui64_flips,
           (unsigned long long)g_ui64_opl_writes, (unsigned)g_ui32_wav_samples, (unsigned long long)g_ui64_sfx_lost,
           (unsigned long long)g_ui64_mbox_reads, (unsigned long long)g_ui64_mbox_bytes, (unsigned)g_ui32_pc, (unsigned)g_aui32_x[1],
           (unsigned long long)g_ui64_fp_ops, (unsigned long long)g_ui64_acc_busy, (unsigned long long)g_s_acc.ui64_px,
           (unsigned long long)g_s_acc.ui64_fills, (unsigned long long)g_ui64_acc_wait,
           (unsigned long long)g_aui64_check[CHK_OVER_STORE], (unsigned long long)g_aui64_check[CHK_AFTER_READ],
           (unsigned long long)g_aui64_check[CHK_STALE]);
    printf("[iss] unit by operation (pixels / commands): VLINE %llu / %llu, MVLINE %llu / %llu, HLINE %llu / %llu, COPY lines %llu / %llu\n",
           (unsigned long long)g_s_acc.aui64_op_px[0], (unsigned long long)g_s_acc.aui64_op_cmds[0],
           (unsigned long long)g_s_acc.aui64_op_px[1], (unsigned long long)g_s_acc.aui64_op_cmds[1],
           (unsigned long long)g_s_acc.aui64_op_px[2], (unsigned long long)g_s_acc.aui64_op_cmds[2],
           (unsigned long long)g_s_acc.aui64_op_px[3], (unsigned long long)g_s_acc.aui64_op_cmds[3]);
}

/* the drawing unit (below the caches' lookup) */
static void acc_push(uint32_t ui32_hi, uint32_t ui32_lo);
static void acc_wait(void);

/* a register read */
static uint32_t io_read(uint32_t ui32_off)
{
/* local variables */
    uint32_t ui32_value;

/* start values */
    ui32_value = 0;
    g_ui64_cycles += IO_CYCLES;
/* the unit's busy bit: the CPU waits until it is idle (it reads "not busy" then) */
    if (ui32_off == R_ACC_HI)
    {
        acc_wait();
    }
    switch (ui32_off)
    {
        case R_ID: ui32_value = LDUKE_ID; break;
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
    g_ui64_cycles += IO_CYCLES;
    switch (ui32_off)
    {
        case R_ACC_LO: g_ui32_acc_lo = ui32_value; break;
        case R_ACC_HI: acc_push(ui32_value, g_ui32_acc_lo); break;
        case R_CTRL:
            if ((ui32_value & CTRL_RESTART) != 0)
            {
                g_ui32_restart = YES;
            }
            break;
        case R_VBASE: g_ui32_vnext = ui32_value; g_ui32_vpending = YES; g_ui64_flips++; break;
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
        default:
/* the unit's parameter window */
            if ((ui32_off >= R_ACC_P0) && (ui32_off < (R_ACC_P0 + (4u * ACC_WINDOW))))
            {
                acc_push(ACC_K_PARAM | ((ui32_off - R_ACC_P0) / 4u), ui32_value);
            }
            break;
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

/* ---- the drawing unit (rtl/dk_accel.v) ---- */

/* a command's time on the unit: it starts when the unit is free */
static void acc_time(uint64_t ui64_cost)
{
/* local variables */
    uint64_t ui64_start;

/* start values */
    ui64_start = (g_ui64_acc_free > g_ui64_cycles) ? g_ui64_acc_free : g_ui64_cycles;
    g_ui64_acc_free = ui64_start + ui64_cost;
    g_ui64_acc_busy += ui64_cost;
    g_aui64_acc_done[g_ui32_acc_pushed % ACC_QUEUE] = g_ui64_acc_free;
    g_ui32_acc_pushed++;
}

/* the oldest deferred command done */
static void acc_pop(void)
{
    g_ui32_exec_seq = g_aui32_dq_seq[g_ui32_dq_r];
    acc_time(acc_model_exec(&g_s_acc, g_aui32_dq_hi[g_ui32_dq_r], g_aui32_dq_lo[g_ui32_dq_r]));
    g_ui32_dq_r = (g_ui32_dq_r + 1u) % ACC_QUEUE;
    g_ui32_dq_n--;
}

/* a command from the CPU: a full FIFO stops it; done at once, or queued (ISS_DEFER) */
static void acc_push(uint32_t ui32_hi, uint32_t ui32_lo)
{
/* local variables */
    uint64_t ui64_free;

/* start values */
    ui64_free = g_aui64_acc_done[g_ui32_acc_pushed % ACC_QUEUE];
    if ((g_ui32_acc_pushed >= ACC_QUEUE) && (ui64_free > g_ui64_cycles))
    {
        g_ui64_acc_wait += ui64_free - g_ui64_cycles;
        g_ui64_cycles = ui64_free;
    }
    if (g_ui32_defer == NO)
    {
        g_ui32_exec_seq = g_ui32_seq;
        acc_time(acc_model_exec(&g_s_acc, ui32_hi, ui32_lo));
    }
    else
    {
/* the queue: the oldest done when it is full */
        if (g_ui32_dq_n == ACC_QUEUE)
        {
            acc_pop();
        }
        g_aui32_dq_hi[(g_ui32_dq_r + g_ui32_dq_n) % ACC_QUEUE] = ui32_hi;
        g_aui32_dq_lo[(g_ui32_dq_r + g_ui32_dq_n) % ACC_QUEUE] = ui32_lo;
        g_aui32_dq_seq[(g_ui32_dq_r + g_ui32_dq_n) % ACC_QUEUE] = g_ui32_seq;
        g_ui32_dq_n++;
    }
}

/* the CPU waits for the unit: every queued command done, the time up to the unit's end */
static void acc_wait(void)
{
    while (g_ui32_dq_n > 0u)
    {
        acc_pop();
    }
    if (g_ui64_acc_free > g_ui64_cycles)
    {
        g_ui64_acc_wait += g_ui64_acc_free - g_ui64_cycles;
        g_ui64_cycles = g_ui64_acc_free;
    }
}

/* the order check: a problem found */
static void check_report(uint32_t ui32_kind, uint32_t ui32_addr, uint32_t ui32_pc)
{
/* local variables */
    static const char *const apc_kind[CHECK_KINDS] =
    {
        "the unit drew over a newer CPU store", "the unit wrote a byte the CPU had read already", "a stale cached load"
    };

/* start values */
    g_aui64_check[ui32_kind]++;
    if (g_aui64_check[ui32_kind] <= CHECK_REPORTS)
    {
        printf("[iss] check: %s: address %07X, pc %08X, %.3f s\n", apc_kind[ui32_kind], (unsigned)ui32_addr, (unsigned)ui32_pc,
               (double)now_us() / US_PER_S);
    }
}

/* the order check: a byte the unit writes (with the sequence of its command) */
static void check_unit_write(uint32_t ui32_addr)
{
    if (g_pui32_cpu_w[ui32_addr] > g_ui32_exec_seq)
    {
        check_report(CHK_OVER_STORE, ui32_addr, g_pui32_cpu_w_pc[ui32_addr]);
    }
    if (g_pui32_cpu_r[ui32_addr] > g_ui32_exec_seq)
    {
        check_report(CHK_AFTER_READ, ui32_addr, g_ui32_pc);
    }
    g_ui32_seq++;
    g_pui32_unit_w[ui32_addr] = g_ui32_seq;
}

/* the order check: a CPU access of the SDRAM (its bytes); a cached load: was its line filled after the unit wrote? */
static void check_cpu(uint32_t ui32_addr, uint32_t ui32_size, uint32_t ui32_store, uint32_t ui32_cached)
{
/* local variables */
    uint32_t ui32_byte;

/* start values */
    ui32_byte = 0;
    g_ui32_seq++;
    for (ui32_byte = 0; ui32_byte < ui32_size; ui32_byte++)
    {
        if (ui32_store == YES)
        {
            g_pui32_cpu_w[ui32_addr + ui32_byte] = g_ui32_seq;
            g_pui32_cpu_w_pc[ui32_addr + ui32_byte] = g_ui32_pc;
        }
        else
        {
/* a load */
            g_pui32_cpu_r[ui32_addr + ui32_byte] = g_ui32_seq;
            if ((ui32_cached == YES) && (g_pui32_unit_w[ui32_addr + ui32_byte] > g_aui32_dfill[(ui32_addr >> LINE_SHIFT) % CACHE_LINES]))
            {
                check_report(CHK_STALE, ui32_addr + ui32_byte, g_ui32_pc);
            }
        }
    }
}

/* where a data address is in the SDRAM (NULL: not SDRAM); counts its cost; the order check */
static uint8_t *data_ptr(uint32_t ui32_addr, uint32_t ui32_store, uint32_t ui32_size)
{
/* local variables */
    uint8_t *pui8_ptr;

/* start values */
    pui8_ptr = NULL;
    if (ui32_addr < SDRAM_SIZE)
    {
        pui8_ptr = g_pui8_sdram + ui32_addr;
/* loads go through the cache (stores write through without waiting) */
        if ((ui32_store == NO) && (cache_miss(g_aui32_dtag, ui32_addr) == YES))
        {
            g_ui64_dmiss++;
            g_ui64_cycles += MISS_CYCLES;
            g_aui32_dfill[(ui32_addr >> LINE_SHIFT) % CACHE_LINES] = g_ui32_seq;
        }
        if (g_pui32_cpu_w != NULL)
        {
            check_cpu(ui32_addr, ui32_size, ui32_store, YES);
        }
    }
    else if ((ui32_addr >= SDRAM_UNCACHED) && (ui32_addr < (SDRAM_UNCACHED + SDRAM_SIZE)))
    {
/* an uncached load waits for its line; a store is posted as any other */
        pui8_ptr = g_pui8_sdram + (ui32_addr - SDRAM_UNCACHED);
        if (ui32_store == NO)
        {
            g_ui64_cycles += UNCACHED_CYCLES;
        }
        if (g_pui32_cpu_w != NULL)
        {
            check_cpu(ui32_addr - SDRAM_UNCACHED, ui32_size, ui32_store, NO);
        }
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
        pui8_ptr = data_ptr(ui32_addr, NO, ui32_size);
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
        pui8_ptr = data_ptr(ui32_addr, YES, ui32_size);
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

/* ---- RV32F ---- */

/* a float register as a float, a float into a register */
static float fget(uint32_t ui32_reg)
{
/* local variables */
    float f_value;

/* start values */
    memcpy(&f_value, &g_aui32_f[ui32_reg], sizeof(f_value));
    return f_value;
}

/* a float into a register */
static void fset(uint32_t ui32_reg, float f_value)
{
    memcpy(&g_aui32_f[ui32_reg], &f_value, sizeof(f_value));
}

/* a float to a 32-bit integer by a rounding mode (0 nearest even, 1 to zero, 2 down, 3 up, 4 nearest away), */
/* saturated as the RISC-V does */
static uint32_t to_int(float f_value, uint32_t ui32_rm, uint32_t ui32_unsigned)
{
/* local variables */
    double d_value;
    uint32_t ui32_r;

/* start values */
    d_value = (double)f_value;
    ui32_r = 0;
    switch (ui32_rm)
    {
        case 1: d_value = trunc(d_value); break;
        case 2: d_value = floor(d_value); break;
        case 3: d_value = ceil(d_value); break;
        case 4: d_value = round(d_value); break;
        default: d_value = nearbyint(d_value); break;
    }
    if (isnan(f_value))
    {
        ui32_r = (ui32_unsigned == YES) ? 0xFFFFFFFFu : 0x7FFFFFFFu;
    }
    else if (ui32_unsigned == YES)
    {
/* unsigned: 0 .. 2^32 - 1 */
        ui32_r = (d_value < 0.0) ? 0u : ((d_value > 4294967295.0) ? 0xFFFFFFFFu : (uint32_t)d_value);
    }
    else
    {
/* signed */
        ui32_r = (d_value < -2147483648.0) ? 0x80000000u : ((d_value > 2147483647.0) ? 0x7FFFFFFFu : (uint32_t)(int32_t)d_value);
    }
    return ui32_r;
}

/* the RISC-V class of a float (a one-hot mask) */
static uint32_t fclass(float f_value)
{
/* local variables */
    uint32_t ui32_bits;
    uint32_t ui32_neg;
    uint32_t ui32_class;

/* start values */
    memcpy(&ui32_bits, &f_value, sizeof(ui32_bits));
    ui32_neg = ui32_bits >> 31;
    ui32_class = 0;
    if (isinf(f_value))
    {
        ui32_class = (ui32_neg != 0) ? 0x001u : 0x080u;
    }
    else if (isnan(f_value))
    {
/* signalling / quiet */
        ui32_class = ((ui32_bits & 0x00400000u) != 0) ? 0x200u : 0x100u;
    }
    else if (f_value == 0.0f)
    {
        ui32_class = (ui32_neg != 0) ? 0x008u : 0x010u;
    }
    else if (fpclassify(f_value) == FP_SUBNORMAL)
    {
/* subnormal */
        ui32_class = (ui32_neg != 0) ? 0x004u : 0x020u;
    }
    else
    {
        ui32_class = (ui32_neg != 0) ? 0x002u : 0x040u;
    }
    return ui32_class;
}

/* one F instruction (OP_FLW .. OP_FP); NO when it is not one (an illegal instruction) */
static uint32_t fp_step(uint32_t ui32_insn, uint32_t ui32_op, uint32_t ui32_a)
{
/* local variables */
    uint32_t ui32_rd;
    uint32_t ui32_rs1;
    uint32_t ui32_rs2;
    uint32_t ui32_f3;
    uint32_t ui32_value;
    uint32_t ui32_done;
    int32_t i32_imm;
    float f_a;
    float f_b;
    float f_c;

/* start values */
    ui32_rd = (ui32_insn >> RD_SHIFT) & REG_MASK;
    ui32_rs1 = (ui32_insn >> RS1_SHIFT) & REG_MASK;
    ui32_rs2 = (ui32_insn >> RS2_SHIFT) & REG_MASK;
    ui32_f3 = (ui32_insn >> F3_SHIFT) & F3_MASK;
    ui32_value = 0;
    ui32_done = YES;
    i32_imm = 0;
    f_a = fget(ui32_rs1);
    f_b = fget(ui32_rs2);
    f_c = fget(ui32_insn >> 27);
    g_ui64_fp_ops++;
    switch (ui32_op)
    {
        case OP_FLW:
/* loads and stores move the program counter themselves */
            i32_imm = (int32_t)ui32_insn >> IMM_I_SHIFT;
            if (load(2u, ui32_a + (uint32_t)i32_imm, &ui32_value) == NO)
            {
                g_aui32_f[ui32_rd] = ui32_value;
                g_ui32_pc += 4u;
            }
            ui32_done = NO;
            break;
        case OP_FSW:
            i32_imm = (int32_t)(((ui32_insn >> 25) << 5) | ((ui32_insn >> RD_SHIFT) & REG_MASK));
            i32_imm = (i32_imm << 20) >> 20;
            store(2u, ui32_a + (uint32_t)i32_imm, g_aui32_f[ui32_rs2]);
            ui32_done = NO;
            break;
        case OP_FMADD: fset(ui32_rd, fmaf(f_a, f_b, f_c)); g_ui64_cycles += FMA_CYCLES; break;
        case OP_FMSUB: fset(ui32_rd, fmaf(f_a, f_b, -f_c)); g_ui64_cycles += FMA_CYCLES; break;
        case OP_FNMSUB: fset(ui32_rd, fmaf(-f_a, f_b, f_c)); g_ui64_cycles += FMA_CYCLES; break;
        case OP_FNMADD: fset(ui32_rd, fmaf(-f_a, f_b, -f_c)); g_ui64_cycles += FMA_CYCLES; break;
        default:
/* OP-FP by funct7 */
            switch (ui32_insn >> F7_SHIFT)
            {
                case 0x00u: fset(ui32_rd, f_a + f_b); g_ui64_cycles += FADD_CYCLES; break;
                case 0x04u: fset(ui32_rd, f_a - f_b); g_ui64_cycles += FADD_CYCLES; break;
                case 0x08u: fset(ui32_rd, f_a * f_b); g_ui64_cycles += FADD_CYCLES; break;
                case 0x0Cu: fset(ui32_rd, f_a / f_b); g_ui64_cycles += FDIV_CYCLES; break;
                case 0x2Cu: fset(ui32_rd, sqrtf(f_a)); g_ui64_cycles += FDIV_CYCLES; break;
                case 0x10u:
/* sign injection */
                    ui32_value = g_aui32_f[ui32_rs1] & 0x7FFFFFFFu;
                    if (ui32_f3 == 0u)
                    {
                        ui32_value |= g_aui32_f[ui32_rs2] & 0x80000000u;
                    }
                    else if (ui32_f3 == 1u)
                    {
                        ui32_value |= ~g_aui32_f[ui32_rs2] & 0x80000000u;
                    }
                    else
                    {
                        ui32_value |= (g_aui32_f[ui32_rs1] ^ g_aui32_f[ui32_rs2]) & 0x80000000u;
                    }
                    g_aui32_f[ui32_rd] = ui32_value;
                    break;
                case 0x14u: fset(ui32_rd, (ui32_f3 == 0u) ? fminf(f_a, f_b) : fmaxf(f_a, f_b)); break;
                case 0x60u: g_aui32_x[ui32_rd] = to_int(f_a, (ui32_f3 == F3_MASK) ? 0u : ui32_f3, ui32_rs2 & 1u); break;
                case 0x70u: g_aui32_x[ui32_rd] = (ui32_f3 == 0u) ? g_aui32_f[ui32_rs1] : fclass(f_a); break;
                case 0x50u:
/* compares: equal, less, less or equal */
                    if (ui32_f3 == 2u)
                    {
                        g_aui32_x[ui32_rd] = (f_a == f_b) ? 1u : 0u;
                    }
                    else if (ui32_f3 == 1u)
                    {
                        g_aui32_x[ui32_rd] = (f_a < f_b) ? 1u : 0u;
                    }
                    else
                    {
                        g_aui32_x[ui32_rd] = (f_a <= f_b) ? 1u : 0u;
                    }
                    break;
                case 0x68u: fset(ui32_rd, ((ui32_rs2 & 1u) != 0) ? (float)ui32_a : (float)(int32_t)ui32_a); break;
                case 0x78u: g_aui32_f[ui32_rd] = ui32_a; break;
                default: ui32_done = NO; trap(EXC_ILLEGAL, ui32_insn); break;
            }
            break;
    }
    if (ui32_done == YES)
    {
        g_ui32_pc += 4u;
    }
    return ui32_done;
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
        case OP_FLW:
        case OP_FSW:
        case OP_FMADD:
        case OP_FMSUB:
        case OP_FNMSUB:
        case OP_FNMADD:
        case OP_FP:
/* the float instructions (they move the program counter or trap themselves) */
            (void)fp_step(ui32_insn, ui32_op, ui32_a);
            break;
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
    g_ui32_pc = BOOT_BASE;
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
    uint8_t *pui8_img;
    uint32_t ui32_len;
    uint32_t ui32_index;
    uint64_t ui64_limit_us;
    uint32_t ui32_next_ev;
    char ac_path[NAME_LEN];
    FILE *ps_hex;
    unsigned int ui32_word;
    uint32_t ui32_done;
    event_t *ps_ev;
    uint32_t ui32_prof_pc;
    uint64_t ui64_prof_cyc;
    char ac_prof[NAME_LEN];
    FILE *ps_prof;

/* start values */
    ui32_prof_pc = 0;
    ui64_prof_cyc = 0;
    ps_prof = NULL;
    pui8_img = NULL;
    ui32_len = 0;
    ui32_index = 0;
    ui64_limit_us = 0;
    ui32_next_ev = 0;
    ps_hex = NULL;
    ui32_word = 0;
    ui32_done = NO;
    ps_ev = NULL;
    if (argc < 6)
    {
        fprintf(stderr, "lduke_iss BOOT.HEX FLASH.BIN CARD_DIR SCRIPT OUT_DIR [max_seconds]\n");
        ui32_done = YES;
    }
    else
    {
        g_pc_card = argv[3];
        g_ui32_defer = (getenv("ISS_DEFER") != NULL) ? YES : NO;
/* the order check's memories */
        if (getenv("ISS_CHECK") != NULL)
        {
            g_pui32_cpu_w = (uint32_t *)calloc(SDRAM_SIZE, sizeof(uint32_t));
            g_pui32_cpu_w_pc = (uint32_t *)calloc(SDRAM_SIZE, sizeof(uint32_t));
            g_pui32_cpu_r = (uint32_t *)calloc(SDRAM_SIZE, sizeof(uint32_t));
            g_pui32_unit_w = (uint32_t *)calloc(SDRAM_SIZE, sizeof(uint32_t));
            g_s_acc.pf_on_write = check_unit_write;
        }
        g_pc_out = argv[5];
        ui64_limit_us = (argc > 6) ? (uint64_t)(atof(argv[6]) * (double)US_PER_S) : (US_PER_S * 60u);
        g_pui8_sdram = (uint8_t *)calloc(SDRAM_SIZE, 1);
        g_s_acc.pui8_mem = g_pui8_sdram;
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
        pui8_img = read_file(argv[2], &ui32_len);
        if (pui8_img != NULL)
        {
            memcpy(g_pui8_flash, pui8_img, (ui32_len < FLASH_SIZE) ? ui32_len : FLASH_SIZE);
            free(pui8_img);
        }
/* the machine runs (the ESP32 lets it go at once: the game reads its files through the mailbox) */
        g_ui32_mctl = MCTL_RUN;
        read_script(argv[4]);
        snprintf(ac_path, sizeof(ac_path), "%s/sound.wav", g_pc_out);
        g_ps_wav = fopen(ac_path, "wb+");
        wav_header(0);
        snprintf(ac_path, sizeof(ac_path), "%s/opl.bin", g_pc_out);
        g_ps_opl = fopen(ac_path, "wb");
        cpu_reset();
        g_ui64_next_frame = US_PER_S / FRAME_HZ;
        g_ui64_next_tick = TICK_PERIOD_US;
    }
/* run: instructions, the frame and tick times, the script */
    while (ui32_done == NO)
    {
        ui32_prof_pc = g_ui32_pc;
        ui64_prof_cyc = g_ui64_cycles;
        step();
/* the profile: the instruction's cycles (with its cache misses) to its address */
        if ((g_ui32_prof_on == YES) && ((ui32_prof_pc / 4u) < PROF_WORDS))
        {
            g_aui64_prof[ui32_prof_pc / 4u] += g_ui64_cycles - ui64_prof_cyc;
        }
/* the trace: every TRACE_EVERY-th instruction */
        if ((g_ps_pctrace != NULL) && (++g_ui32_trace_n == TRACE_EVERY))
        {
            g_ui32_trace_n = 0;
            fwrite(&ui32_prof_pc, sizeof(ui32_prof_pc), 1, g_ps_pctrace);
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
            else if (strcmp(ps_ev->ac_cmd, "profon") == 0)
            {
                memset(g_aui64_prof, 0, sizeof(g_aui64_prof));
                g_ui32_prof_on = YES;
                snprintf(ac_prof, sizeof(ac_prof), "%s/pctrace.bin", g_pc_out);
                g_ps_pctrace = fopen(ac_prof, "wb");
            }
            else if (strcmp(ps_ev->ac_cmd, "profsave") == 0)
            {
/* the profile into OUT_DIR/NAME; the trace closed */
                g_ui32_prof_on = NO;
                if (g_ps_pctrace != NULL)
                {
                    fclose(g_ps_pctrace);
                    g_ps_pctrace = NULL;
                }
                snprintf(ac_prof, sizeof(ac_prof), "%s/%s", g_pc_out, ps_ev->ac_arg);
                ps_prof = fopen(ac_prof, "wb");
                if (ps_prof != NULL)
                {
                    fwrite(g_aui64_prof, sizeof(uint64_t), PROF_WORDS, ps_prof);
                    fclose(ps_prof);
                }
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
    if (g_ps_wav != NULL)
    {
        stats();
        wav_header(g_ui32_wav_samples);
        fclose(g_ps_wav);
        fclose(g_ps_opl);
    }
    return 0;
}
