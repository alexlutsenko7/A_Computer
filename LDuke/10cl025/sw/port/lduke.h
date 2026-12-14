/* lduke.h -- LDuke's port of Duke Nukem 3D: what its own files share (not part of Chocolate Duke3D's sources) */
#ifndef LDUKE_H
#define LDUKE_H

/* the sized types, the machine */
#include <stdint.h>
#include "lduke_hw.h"

/* ---- start.S ---- */
/* interrupts off: the old state for ints_restore */
uint32_t ints_off(void);
void ints_restore(uint32_t ui32_state);
/* the timer interrupt on */
void ints_start(void);

/* ---- dk_trap.c ---- */
/* the trap entry's C part: the address to go on at */
uint32_t trap_handler(uint32_t *pui32_frame, uint32_t ui32_cause, uint32_t ui32_epc, uint32_t ui32_tval);
/* misaligned accesses emulated so far */
extern uint32_t g_ui32_misaligned;

/* ---- dk_con.c: the text screen (start-up messages, errors) ---- */
/* a character / a string on the text screen (before the game's picture runs) */
void con_putc(char c_char);
void con_puts(const char *pc_text);
/* the text screen on / off: off once the game shows its own picture */
void con_enable(uint32_t ui32_on);
/* a whole message box over the picture, then wait for a key or button (errors) */
void con_fatal(const char *pc_text);

/* ---- dk_time.c ---- */
/* microseconds since the start, 64 bits (the register's 32 bits extended) */
uint64_t time_us(void);

/* ---- dk_files.c ---- */
/* a small file of the card whole into a buffer: the bytes, or -1 */
int32_t file_get(const char *pc_name, char *pc_buf, uint32_t ui32_max);
/* a small file to the card (a new one): 0, or -1 */
int32_t file_put(const char *pc_name, const char *pc_buf, uint32_t ui32_len);

/* ---- dk_display.c: the screen, the palette, the timer ---- */
/* the key event the game's keyhandler reads next (a scan code byte, +128 when let go) */
void display_setkey(uint32_t ui32_code);
/* the frame the game draws into now (320 x 200 bytes) */
uint8_t *display_frame(void);
/* the palette as the game set it last (256 x red, green, blue, 0 .. 63) */
extern uint8_t g_aui8_palette[768];

/* ---- dk_input.c ---- */
/* the keyboard, joysticks and pads: key events to the game (its keyhandler) */
void input_poll(void);
/* one key event to the game: a PC scan code (set 1; 0xE0 prefix for the extended keys), pressed or let go */
void input_scancode(uint32_t ui32_code, uint32_t ui32_down);

/* ---- dk_menu.c: the pad menu (cheat codes) ---- */
/* open / closed */
extern uint32_t g_ui32_menu_open;
/* open it, or close it when it is open */
void menu_toggle(void);
/* while it is open: PAD_* buttons newly pressed */
void menu_buttons(uint32_t ui32_pressed);
/* draw it into the frame (320 x 200 bytes) */
void menu_draw(uint8_t *pui8_frame);
/* one step of typing a chosen code (one key a frame) */
void menu_type_step(void);

/* ---- dk_sound.c ---- */
/* the 140 Hz tick: sound effects into the FIFO, the music's tasks */
void sound_tick(void);

/* ---- dk_task.c: Apogee's task scheduler (task_man.h) on the 140 Hz tick ---- */
/* one 140 Hz step: every task called as often as its rate asks */
void task_tick(void);

/* ---- dk_opl.c ---- */
/* the OPL2 to silence (all channels off) */
void opl_reset(void);

#endif
