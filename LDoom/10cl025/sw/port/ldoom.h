/* ldoom.h -- LDoom's port of Doom: what its own files share (not part of id's sources) */
#ifndef LDOOM_H
#define LDOOM_H

/* the sized types, the machine */
#include <stdint.h>
#include "ldoom_hw.h"

/* ---- start.S ---- */
/* interrupts off: the old state for ints_restore */
uint32_t ints_off(void);
void ints_restore(uint32_t ui32_state);
/* the timer interrupt on */
void ints_start(void);

/* ---- ldoom_trap.c ---- */
/* the trap entry's C part: the address to go on at */
uint32_t trap_handler(uint32_t *pui32_frame, uint32_t ui32_cause, uint32_t ui32_epc, uint32_t ui32_tval);
/* misaligned accesses emulated so far */
extern uint32_t g_ui32_misaligned;

/* ---- ldoom_con.c: the text screen (start-up messages, errors) ---- */
/* a character / a string on the text screen (before the game's picture runs) */
void con_putc(char c_char);
void con_puts(const char *pc_text);
/* the text screen on / off: off once the game shows its own picture */
void con_enable(uint32_t ui32_on);
/* a whole message box over the picture, then wait for a key or button (errors) */
void con_fatal(const char *pc_text);

/* ---- ldoom_time.c ---- */
/* microseconds since the start, 64 bits (the register's 32 bits extended) */
uint64_t time_us(void);

/* ---- ldoom_files.c ---- */
/* the WAD as the ESP32 loaded it: set up its name for Doom (IdentifyVersion) */
void files_init(void);
/* the WAD's name as Doom looks for it ("doom2.wad", ...), "" when no WAD */
const char *files_iwad(void);
/* the ESP32 file service: read a whole file (8.3 name) into a new buffer; MBOX_OK or an error */
int32_t files_read(const char *pc_name83, uint8_t **ppui8_data, uint32_t *pui32_len);
/* write a whole file */
int32_t files_write(const char *pc_name83, const uint8_t *pui8_data, uint32_t ui32_len);
/* the C library's file calls (syscalls.c): open (a descriptor or -1), read, write, seek, size, close */
int32_t files_open(const char *pc_path, int32_t i32_flags);
int32_t files_read_fd(int32_t i32_fd, uint8_t *pui8_buf, uint32_t ui32_len);
int32_t files_write_fd(int32_t i32_fd, const uint8_t *pui8_buf, uint32_t ui32_len);
/* the file calls behind newlib's open, read, write, lseek, fstat and close */
int32_t files_lseek(int32_t i32_fd, int32_t i32_offset, int32_t i32_whence);
int32_t files_size(int32_t i32_fd);
int32_t files_close(int32_t i32_fd);

/* ---- ldoom_input.c ---- */
/* read the keyboard, joysticks and pads, post Doom's events */
void input_poll(void);
/* post one key press (down + up) */
void input_key(int32_t i32_key);

/* ---- ldoom_menu.c: the pad menu (cheats, automap, warp) ---- */
/* open / closed */
extern uint32_t g_ui32_menu_open;
/* open it, or close it when it is open */
void menu_toggle(void);
/* while it is open: PAD_* buttons newly pressed; a Doom key pressed on the keyboard */
void menu_buttons(uint32_t ui32_pressed);
void menu_key(int32_t i32_key);
/* draw it into a frame (320 x 200 bytes) */
void menu_draw(uint8_t *pui8_frame);

/* ---- ldoom_sound.c ---- */
/* the 140 Hz tick: sound effects into the FIFO, the music's events */
void sound_tick(void);

/* ---- ldoom_music.c ---- */
/* one 140 Hz step of the music */
void music_tick(void);
/* the OPL2 set up (silence), the instruments from GENMIDI */
void music_init(void);

#endif
