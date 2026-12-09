/* ldoom_iss.c -- LDoom: instruction set simulator of the whole machine (PC test tool) */
/* */
/* Runs the real boot ROM (rtl/dm_boot.hex) and the real program (from a flash image with the */
/* machine's ROM area, as the menu installs it) on an RV32IM model of the VexRiscv with the */
/* machine's registers (sw/common/ldoom_hw.h): flash SPI, video (frame buffer switch at 60 Hz, */
/* palette), sound FIFO (written to a .wav), OPL writes (logged), the ESP32 mailbox (files in a */
/* PC folder, as the card's WAD folder), keys / pads / joysticks from a script. */
/* */
/* Time: the CPU is counted in estimated cycles at 56 MHz: one per instruction, plus cache misses */
/* (4 KB direct-mapped instruction and data caches with 32-byte lines, as the VexRiscv), division, */
/* taken branches and uncached accesses. The estimate gives Doom's frame rate on the machine. */
/* */
/* ldoom_iss FLASH.BIN WAD CARD_DIR SCRIPT OUT_DIR [max_seconds] */
/* script lines: <ms> keys|pads|joys <hex> | <ms> shot <name> | <ms> stats | <ms> quit */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
/* the machine's map */
#include "../../sw/common/ldoom_hw.h"

/* the CPU's clock; the video's frame rate */
#define CPU_HZ 56000000ull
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
#define CACHE_LINES 128u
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
    char ac_name[MBOX_NAME_MAX + 1u];
    char ac_path[NAME_LEN];
    uint8_t *pui8_data;
    uint32_t ui32_len;
    uint32_t ui32_max;
    FILE *ps_file;

/* start values */
    pui32_box = (uint32_t *)(g_pui8_sdram + MBOX_BASE);
    memcpy(ac_name, g_pui8_sdram + MBOX_BASE + MBOX_NAME, MBOX_NAME_MAX);
    ac_name[MBOX_NAME_MAX] = '\0';
    card_path(ac_name, ac_path);
    pui8_data = NULL;
    ui32_len = 0;
    ui32_max = pui32_box[MBOX_LEN / 4u];
    ps_file = NULL;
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
        printf("[iss] mailbox read %s: %d\n", ac_name, (int)pui32_box[MBOX_RESULT / 4u]);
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
           "misaligned traps %llu, flips %llu, OPL writes %llu, sound samples %u (lost %llu)\n",
           (double)now_us() / US_PER_S, (unsigned long long)g_ui64_instr, (unsigned long long)g_ui64_cycles,
           (double)g_ui64_cycles / (double)(g_ui64_instr + 1u), (unsigned long long)g_ui64_imiss,
           (unsigned long long)g_ui64_dmiss, (unsigned long long)g_ui64_traps, (unsigned long long)g_ui64_flips,
           (unsigned long long)g_ui64_opl_writes, (unsigned)g_ui32_wav_samples, (unsigned long long)g_ui64_sfx_lost);
}

/* a register read */
static uint32_t io_read(uint32_t ui32_off)
{
/* local variables */
    uint32_t ui32_value;

/* start values */
    ui32_value = 0;
    switch (ui32_off)
    {
        case R_ID: ui32_value = LDOOM_ID; break;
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
    switch (ui32_off)
    {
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
/* loads go through the cache (stores write through without waiting) */
        if ((ui32_store == NO) && (cache_miss(g_aui32_dtag, ui32_addr) == YES))
        {
            g_ui64_dmiss++;
            g_ui64_cycles += MISS_CYCLES;
        }
    }
    else if ((ui32_addr >= SDRAM_UNCACHED) && (ui32_addr < (SDRAM_UNCACHED + SDRAM_SIZE)))
    {
        pui8_ptr = g_pui8_sdram + (ui32_addr - SDRAM_UNCACHED);
        g_ui64_cycles += UNCACHED_CYCLES;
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
/* the WAD as the ESP32 loads it */
        pui8_wad = read_file(argv[3], &ui32_len);
        if ((pui8_wad == NULL) || (ui32_len > WAD_MAX))
        {
            fprintf(stderr, "no WAD %s\n", argv[3]);
            ui32_done = YES;
        }
        else
        {
            memcpy(g_pui8_sdram + WAD_BASE, pui8_wad, ui32_len);
            ((uint32_t *)(g_pui8_sdram + WADINFO_BASE))[0] = WADINFO_MAGIC;
            ((uint32_t *)(g_pui8_sdram + WADINFO_BASE))[1] = ui32_len;
            pc_base = strrchr(argv[3], '/');
            pc_base = (pc_base == NULL) ? argv[3] : (pc_base + 1);
            for (ui32_index = 0; (pc_base[ui32_index] != '\0') && (ui32_index < (WADINFO_NAME_MAX - 1u)); ui32_index++)
            {
                g_pui8_sdram[WADINFO_BASE + WADINFO_NAME + ui32_index] = (uint8_t)toupper((unsigned char)pc_base[ui32_index]);
            }
            free(pui8_wad);
            g_ui32_mctl = MCTL_RUN | MCTL_WAD;
        }
        read_script(argv[5]);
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
        step();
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
    if (g_ps_wav != NULL)
    {
        stats();
        wav_header(g_ui32_wav_samples);
        fclose(g_ps_wav);
        fclose(g_ps_opl);
    }
    return 0;
}
