/* lq_trap.c -- LQuake (from LDoom's ldoom_trap.c): traps and interrupts (start.S saves the registers, this decides) */
/* */
/* - the 140 Hz tick interrupt: the sound (q2_snd.c) */
/* - a misaligned load or store (the CPU traps them; the game data was made on a PC, which does */
/* not care): done byte by byte here, the program goes on after the instruction */
/* - anything else: the error screen with the cause and the address */
#include <stdint.h>
#include <stdio.h>
/* the port */
#include "lquake.h"

/* mcause: the interrupt bit, the timer interrupt's code */
#define CAUSE_IRQ 0x80000000u
#define CAUSE_CODE 0x7FFFFFFFu
#define IRQ_TIMER 7u
/* mcause: misaligned load, misaligned store */
#define EXC_LOAD_MISALIGNED 4u
#define EXC_STORE_MISALIGNED 6u
/* an instruction's length */
#define INSN_BYTES 4u
/* instruction fields: opcode, rd, funct3, rs2 */
#define OPCODE_MASK 0x7Fu
#define RD_SHIFT 7u
#define REG_MASK 0x1Fu
#define FUNCT3_SHIFT 12u
#define FUNCT3_MASK 0x7u
#define RS2_SHIFT 20u
/* opcodes: load, store */
#define OP_LOAD 0x03u
#define OP_STORE 0x23u
/* funct3: byte, half, word, byte unsigned, half unsigned */
#define F3_B 0u
#define F3_H 1u
#define F3_W 2u
#define F3_BU 4u
#define F3_HU 5u
/* bytes of a half word, a word; bits of a byte */
#define HALF_BYTES 2u
#define WORD_BYTES 4u
#define BYTE_BITS 8u
/* a byte's mask; sign bits of a byte and a half word */
#define BYTE_MASK 0xFFu
#define SIGN_8 0x80u
#define EXT_8 0xFFFFFF00u
#define SIGN_16 0x8000u
#define EXT_16 0xFFFF0000u
/* the error text's length */
#define TEXT_LEN 160
/* yes / no */
#define YES 1u
#define NO 0u

/* misaligned accesses emulated so far */
uint32_t g_ui32_misaligned = 0;

/* the access width of a load / store funct3 (0: not a load / store this file knows) */
static uint32_t access_bytes(uint32_t ui32_f3)
{
/* local variables */
    uint32_t ui32_bytes;

/* start values */
    ui32_bytes = 0;
/* half words and words are the ones that can be misaligned */
    if ((ui32_f3 == F3_H) || (ui32_f3 == F3_HU))
    {
        ui32_bytes = HALF_BYTES;
    }
    else if (ui32_f3 == F3_W)
    {
/* a word */
        ui32_bytes = WORD_BYTES;
    }
    return ui32_bytes;
}

/* a misaligned load or store done byte by byte: YES when it was one */
static uint32_t emulate(uint32_t *pui32_frame, uint32_t ui32_insn, uint32_t ui32_addr)
{
/* local variables */
    uint32_t ui32_op;
    uint32_t ui32_f3;
    uint32_t ui32_bytes;
/* the access */
    uint32_t ui32_index;
    uint32_t ui32_value;
    uint32_t ui32_reg;
/* the register, the memory */
    volatile uint8_t *pui8_mem;
/* the register and the memory */
    uint32_t ui32_done;

/* start values */
    ui32_op = ui32_insn & OPCODE_MASK;
    ui32_f3 = (ui32_insn >> FUNCT3_SHIFT) & FUNCT3_MASK;
    ui32_bytes = access_bytes(ui32_f3);
/* the access, byte by byte */
    ui32_index = 0;
    ui32_value = 0;
    ui32_reg = 0;
/* the bytes' address */
    pui8_mem = (volatile uint8_t *)ui32_addr;
    ui32_done = NO;
/* a load: the bytes into the destination register (x0 stays 0) */
    if ((ui32_op == OP_LOAD) && (ui32_bytes != 0))
    {
        for (ui32_index = 0; ui32_index < ui32_bytes; ui32_index++)
        {
            ui32_value |= (uint32_t)pui8_mem[ui32_index] << (ui32_index * BYTE_BITS);
        }
/* a half word with its sign */
        if ((ui32_f3 == F3_H) && ((ui32_value & SIGN_16) != 0))
        {
            ui32_value |= EXT_16;
        }
        ui32_reg = (ui32_insn >> RD_SHIFT) & REG_MASK;
/* x0 stays 0 */
        if (ui32_reg != 0)
        {
/* x0 stays 0 */
            pui32_frame[ui32_reg] = ui32_value;
        }
        ui32_done = YES;
    }
/* a store: the source register's bytes */
    else if ((ui32_op == OP_STORE) && (ui32_bytes != 0))
    {
        ui32_value = pui32_frame[(ui32_insn >> RS2_SHIFT) & REG_MASK];
        for (ui32_index = 0; ui32_index < ui32_bytes; ui32_index++)
        {
/* the bytes, lowest first */
            pui8_mem[ui32_index] = (uint8_t)((ui32_value >> (ui32_index * BYTE_BITS)) & BYTE_MASK);
        }
        ui32_done = YES;
    }
    return ui32_done;
}

/* the trap entry's C part (start.S): the address to go on at */
uint32_t trap_handler(uint32_t *pui32_frame, uint32_t ui32_cause, uint32_t ui32_epc, uint32_t ui32_tval)
{
/* local variables */
    char ac_text[TEXT_LEN];
    uint32_t ui32_next;
    uint32_t ui32_insn;

/* start values */
    ui32_next = ui32_epc;
    ui32_insn = 0;
/* the tick: sound, music; the instruction runs when the handler returns */
    if ((ui32_cause & CAUSE_IRQ) != 0)
    {
        if ((ui32_cause & CAUSE_CODE) == IRQ_TIMER)
        {
            sound_tick();
        }
    }
/* misaligned: emulated, then the next instruction */
    else if ((ui32_cause == EXC_LOAD_MISALIGNED) || (ui32_cause == EXC_STORE_MISALIGNED))
    {
        ui32_insn = *(volatile uint32_t *)ui32_epc;
        if (emulate(pui32_frame, ui32_insn, ui32_tval) == YES)
        {
/* counted for the debugger */
            g_ui32_misaligned++;
            ui32_next = ui32_epc + INSN_BYTES;
        }
        else
        {
/* any other instruction: shown */
            snprintf(ac_text, sizeof(ac_text), "CPU: misaligned access not emulated\nat %08lX (%08lX)",
                     (unsigned long)ui32_epc, (unsigned long)ui32_insn);
/* not a load or store: shown */
            con_fatal(ac_text);
        }
    }
/* anything else ends the game with a message */
    else
    {
        snprintf(ac_text, sizeof(ac_text), "CPU trap %lu at %08lX\naddress %08lX",
                 (unsigned long)ui32_cause, (unsigned long)ui32_epc, (unsigned long)ui32_tval);
        con_fatal(ac_text);
    }
/* the next instruction, or the same one after an interrupt */
    return ui32_next;
}
