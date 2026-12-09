/* ldoom_hw.h -- LDoom: the machine as its program sees it (memory map, registers, ESP32 mailbox) */
/* */
/* Shared by the boot ROM (sw/boot), the Doom port (sw/port) and the instruction set simulator */
/* (sim/iss). The FPGA side is rtl/dm_soc.v; the ESP32 side is ESP32/v2/src/doom.cpp. */
/* */
/* CPU: VexRiscv RV32IM. The data cache does not cache addresses with bit 31 set: SDRAM_UNCACHED */
/* reaches the same SDRAM without the cache (the ESP32's mailbox and file buffer). */
#ifndef LDOOM_HW_H
#define LDOOM_HW_H

/* the sized types */
#include <stdint.h>

/* ---- address map ---- */
/* SDRAM, 32 MB, cached */
#define SDRAM_BASE 0x00000000u
#define SDRAM_SIZE 0x02000000u
/* the same SDRAM without the data cache */
#define SDRAM_UNCACHED 0x80000000u
/* the boot ROM (FPGA block RAM, 1 KB): the reset vector */
#define BOOT_BASE 0x10000000u
#define BOOT_SIZE 0x00000400u
/* the registers */
#define IO_BASE 0xF0000000u

/* ---- SDRAM layout ---- */
/* the program (code, data, bss) as the boot ROM copies it from the flash */
#define PROG_BASE 0x00000000u
#define PROG_MAX 0x00100000u
/* the C library's heap: from the end of the program up to here */
#define HEAP_END 0x00200000u
/* Doom's zone memory */
#define ZONE_BASE 0x00200000u
#define ZONE_SIZE 0x00800000u
/* the stack (256 KB below STACK_TOP) */
#define STACK_TOP 0x00A40000u
/* the two frame buffers shown by the video (320 x 200 bytes each) */
#define FB0_BASE 0x00A40000u
#define FB1_BASE 0x00A50000u
/* the ESP32 mailbox (MBOX_* below) and the file buffer behind it */
#define MBOX_BASE 0x00A60000u
#define XFER_BASE 0x00A61000u
#define XFER_MAX 0x0009F000u
/* the WAD file as the ESP32 loaded it, and its description */
#define WADINFO_BASE 0x00BFF000u
#define WAD_BASE 0x00C00000u
#define WAD_MAX 0x01400000u

/* ---- the picture ---- */
/* Doom's screen */
#define SCR_W 320
#define SCR_H 200
#define SCR_BYTES 64000u

/* ---- registers (32 bits each, at IO_BASE + offset) ---- */
/* R: the machine's ID */
#define R_ID 0x00u
/* R: microseconds since the CPU started */
#define R_USEC 0x04u
/* W: bit 0 = the LED; bit 31 = restart the CPU (boot ROM, program copied again) */
#define R_CTRL 0x08u
/* R: the keyboard's last report: {modifiers, key 1, key 2, key 3} (USB HID codes) */
#define R_KEYS 0x0Cu
/* R: the pad board's pads: [11:0] pad 1, [23:12] pad 2 (PAD_* bits), [24] / [25] pad 1 / 2 is a */
/* Mega Drive pad, [26] / [27] it has six buttons */
#define R_PADS 0x10u
/* R: [4:0] DB9-1, [9:5] DB9-2 (JOY_* bits, 1 = pressed); [16] the ESP32's screen (OSD) is open */
#define R_JOYS 0x14u
/* W: the SDRAM address of the frame to show (taken at the next frame start); */
/* R: [15:0] frames shown since the start, [31] a written address is not taken yet */
#define R_VBASE 0x18u
/* W: a palette entry: [31:24] index, [23:16] red, [15:8] green, [7:0] blue */
#define R_PAL 0x1Cu
/* W: [15:0] a sound sample (signed, 11025 Hz) into the FIFO; R: [11:0] free FIFO places */
#define R_SFX 0x20u
/* W: [8] OPL address bit, [7:0] data: one write to the OPL2; R: bit 0 = the last write is not done */
#define R_OPL 0x24u
/* W: [8] flash selected (nCS low), [9] go: shift [7:0] out and a byte in; R: [7:0] the byte */
/* in, [31] busy */
#define R_FLASH 0x28u
/* W: 1 = a request to the ESP32 is in the mailbox; R: bit 0 = the request is not done yet */
#define R_MBOX 0x2Cu
/* R: the ESP32's control word (MCTL_* bits) */
#define R_MCTL 0x30u
/* W: bit 0 = the 140 Hz tick interrupt on, bit 1 = clear a pending tick; R: bit 0 = pending */
#define R_TICK 0x34u
/* W: a character for the debug output (the simulator prints it; the FPGA ignores it) */
#define R_DEBUG 0x38u

/* the value of R_ID: "LDM1" */
#define LDOOM_ID 0x314D444Cu
/* R_CTRL bits */
#define CTRL_LED 0x00000001u
#define CTRL_RESTART 0x80000000u
/* R_VBASE: the written address is not taken yet; the frame counter's mask */
#define VBASE_PENDING 0x80000000u
#define VBASE_FRAMES 0x0000FFFFu
/* R_PAL: where the index sits */
#define PAL_INDEX_SHIFT 24
/* R_SFX: the free places */
#define SFX_FREE_MASK 0x00000FFFu
/* R_OPL: the address bit; busy */
#define OPL_ADDR 0x00000100u
#define OPL_BUSY 0x00000001u
/* R_FLASH bits */
#define FLASH_SEL 0x00000100u
#define FLASH_GO 0x00000200u
#define FLASH_BUSY 0x80000000u
#define FLASH_DATA 0x000000FFu
/* R_MBOX: pending */
#define MBOX_PENDING 0x00000001u
/* R_TICK bits */
#define TICK_ON 0x00000001u
#define TICK_CLEAR 0x00000002u
#define TICK_PENDING 0x00000001u
/* R_JOYS: the OSD is open */
#define JOYS_OSD 0x00010000u
/* R_JOYS: where DB9-2 sits */
#define JOYS_DB9_2_SHIFT 5
/* R_PADS: where pad 2 sits, the Mega Drive pad and six-button flags */
#define PADS_PAD2_SHIFT 12
#define PADS_MD1 0x01000000u
#define PADS_MD2 0x02000000u
#define PADS_SIX1 0x04000000u
#define PADS_SIX2 0x08000000u
/* the bits of one pad (md_pads.v): Right, Left, Down, Up, A, B, C, Start, Z, Y, X, Mode */
#define PAD_RIGHT 0x001u
#define PAD_LEFT 0x002u
#define PAD_DOWN 0x004u
#define PAD_UP 0x008u
#define PAD_A 0x010u
#define PAD_B 0x020u
#define PAD_C 0x040u
#define PAD_START 0x080u
#define PAD_Z 0x100u
#define PAD_Y 0x200u
#define PAD_X 0x400u
#define PAD_MODE 0x800u
#define PAD_MASK 0xFFFu
/* the bits of one DB9 joystick */
#define JOY_UP 0x01u
#define JOY_DOWN 0x02u
#define JOY_LEFT 0x04u
#define JOY_RIGHT 0x08u
#define JOY_FIRE 0x10u
#define JOY_MASK 0x1Fu

/* the ESP32's control word (R_MCTL; written by the ESP32): */
/* [31] the CPU runs (0: held in reset), [30] a WAD file is loaded, [29] hold: the game waits */
/* before its next frame (the ESP32 reads the picture for Print Screen), [6:0] the 256 KB page of */
/* the ESP32's memory commands */
#define MCTL_RUN 0x80000000u
#define MCTL_WAD 0x40000000u
#define MCTL_HOLD 0x20000000u

/* ---- the picture for Print Screen (SHOT_BASE, through SDRAM_UNCACHED; written by the game) ---- */
/* +0 magic "SHOT", +4 the SDRAM address of the frame shown, +8 the palette (256 x red, green, blue) */
#define SHOT_BASE (MBOX_BASE + 0x400u)
#define SHOT_MAGIC 0x544F4853u
#define SHOT_FRAME 4u
#define SHOT_PAL 8u

/* ---- the WAD description (WADINFO_BASE, written by the ESP32 before MCTL_WAD) ---- */
/* +0 magic, +4 length in bytes, +8 the file's name (8.3, NUL terminated, 16 bytes) */
#define WADINFO_MAGIC 0x49444157u
#define WADINFO_LEN 4u
#define WADINFO_NAME 8u
#define WADINFO_NAME_MAX 16u

/* ---- the mailbox (MBOX_BASE, through SDRAM_UNCACHED) ---- */
/* +0 the request, +4 the length, +8 the result, +12 the file's size, +16 the file's 8.3 name */
/* (16 bytes, NUL terminated). READ: MBOX_LEN = the most bytes wanted (0: all); the answer: */
/* MBOX_LEN = the bytes put into XFER_BASE, MBOX_SIZE = the file's whole size. WRITE: MBOX_LEN = */
/* the bytes to write from XFER_BASE. */
#define MBOX_OP 0u
#define MBOX_LEN 4u
#define MBOX_RESULT 8u
#define MBOX_SIZE 12u
#define MBOX_NAME 16u
#define MBOX_NAME_MAX 16u
/* requests: read a file into XFER_BASE; write a file (both in the WAD's folder on the card) */
#define MBOX_OP_READ 1u
#define MBOX_OP_WRITE 2u
/* results */
#define MBOX_OK 0
#define MBOX_ENOFILE (-1)
#define MBOX_EIO (-2)
#define MBOX_ETOOBIG (-3)

/* ---- the program image in the flash (the machine's ROM area + 0x1000) ---- */
/* +0 magic "LDMB", +4 length, +8 the sum of the program's 32-bit words, +12 not used, +16 the */
/* program (copied to PROG_BASE) */
#define IMG_MAGIC 0x424D444Cu
#define IMG_HEADER 16u
/* the flash: the three ROM areas, the image inside an area, the machine's tag A5 5A 5A A5 */
#define FLASH_AREA_1 0x200000u
#define FLASH_AREA_2 0x400000u
#define FLASH_AREA_3 0x600000u
#define FLASH_IMG_OFFSET 0x1000u
#define FLASH_TAG 0xA55A5AA5u

/* ---- the sound ---- */
/* the sound effects' rate, the tick interrupt's rate */
#define SFX_RATE 11025
#define TICK_HZ 140

/* a register */
#define IO_REG(off) (*(volatile uint32_t *)(IO_BASE + (off)))

#endif
