/* lquake.h -- LQuake's port of Quake II: what its own files share (not part of id's sources) */
#ifndef LQUAKE_H
#define LQUAKE_H

/* the sized types, the machine */
#include <stdint.h>
#include "lquake_hw.h"

/* ---- start.S ---- */
/* interrupts off: the old state for ints_restore */
uint32_t ints_off(void);
void ints_restore(uint32_t ui32_state);
/* the timer interrupt on */
void ints_start(void);

/* ---- lq_trap.c ---- */
/* the trap entry's C part: the address to go on at */
uint32_t trap_handler(uint32_t *pui32_frame, uint32_t ui32_cause, uint32_t ui32_epc, uint32_t ui32_tval);
/* misaligned accesses emulated so far */
extern uint32_t g_ui32_misaligned;

/* ---- lq_con.c: the text screen (start-up messages, errors) ---- */
/* a character / a string on the text screen (before the game's picture runs) */
void con_putc(char c_char);
void con_puts(const char *pc_text);
/* the text screen on / off: off once the game shows its own picture */
void con_enable(uint32_t ui32_on);
/* a whole message box over the picture, then wait for a key or button (errors) */
void con_fatal(const char *pc_text);
/* the text screen is on; its picture (set up first if need be) */
uint32_t con_is_on(void);
uint8_t *con_frame(void);
/* a text in the 8 x 16 font at a pixel place of a 320-pixel-wide picture, in two palette colours */
void con_text(uint8_t *pui8_frame, uint32_t ui32_px, uint32_t ui32_py, const char *pc_text, uint8_t ui8_fg, uint8_t ui8_bg);

/* ---- q2_vid.c ---- */
/* one palette entry (0xRRGGBB) set and remembered; the entry nearest to a colour */
void pal_set(uint32_t ui32_index, uint32_t ui32_rgb);
uint8_t pal_nearest(uint32_t ui32_rgb);
/* the game's picture handed to the video last (uncached) */
uint8_t *vid_shown(void);
/* the picture on the screen (its SDRAM address) noted for Print Screen */
void shot_frame(uint32_t ui32_frame);

/* ---- q2_files.c ---- */
/* a small file of the card into a buffer (the bytes, or -1); a small file to the card (0, or -1) */
int32_t file_get(const char *pc_name, char *pc_buf, uint32_t ui32_max);
int32_t file_put(const char *pc_name, const char *pc_buf, uint32_t ui32_len);

/* ---- lq_sv.c ---- */
/* the map (or demo) the server runs or loads, "" while it runs none */
const char *sv_map(void);

/* ---- lq_cheat.c: the LQuake menu (cheat commands) ---- */
/* the menu is open */
extern uint32_t g_ui32_cheat_open;
/* open (while a level runs) / close; buttons pressed (PAD_* bits) or a key (Quake II's number) while open */
void cheat_toggle(void);
void cheat_buttons(uint32_t ui32_pressed);
void cheat_key(int32_t i32_key);
/* the menu over the frame being drawn */
void cheat_draw(uint8_t *pui8_frame);

/* ---- lq_load.c: the loading bar ---- */
/* bytes that came from the card (counted while Quake II loads; the bar redrawn now and then) */
void load_bytes(uint32_t ui32_bytes);
/* a frame was handed to the video: a loading that has ended is over (its size remembered) */
void load_frame(void);

/* ---- lq_time.c ---- */
/* microseconds since the start, 64 bits (the register's 32 bits extended) */
uint64_t time_us(void);

/* ---- q2_snd.c ---- */
/* the 140 Hz tick: the mixed sound into the FIFO */
void sound_tick(void);

#endif
