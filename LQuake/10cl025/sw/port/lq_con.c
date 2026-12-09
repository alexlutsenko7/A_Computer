/* lq_con.c -- LQuake (from LDoom's ldoom_con.c): the text screen (start-up messages, error messages) */
/* */
/* 40 x 12 characters of 8 x 16 pixels in frame buffer 0 (320 x 200), grey on black, like the */
/* PC's start-up screen. The program's printf output comes here (syscalls.c) until the game */
/* shows its own picture (con_enable(0)). con_fatal: a whole screen with the message, then the */
/* machine waits for a key or button and starts the program again. */
#include <stdint.h>
#include <string.h>
/* the port, the font */
#include "lquake.h"
#include "font8x16.h"

/* characters per line, lines, a character's size */
#define CON_COLS 40u
#define CON_ROWS 12u
#define CHAR_W 8u
#define CHAR_H 16u
/* the font's characters */
#define FONT_CHARS 128u
/* palette entries of the text screen: background, text, title */
#define C_BACK 0u
#define C_TEXT 1u
#define C_TITLE 2u
/* their colours */
#define RGB_BACK 0x000000u
#define RGB_TEXT 0xB0B0B0u
#define RGB_TITLE 0xFF4040u
/* the left pixel of a font row */
#define FONT_LEFT 0x80u
/* control characters */
#define CHAR_NL '\n'
#define CHAR_CR '\r'
#define CHAR_TAB '\t'
#define CHAR_BS '\b'
#define CHAR_SPACE ' '
/* a tab's width */
#define TAB_W 4u
/* the error screen's title */
#define FATAL_TITLE "LQuake stopped"
/* the error screen's last line */
#define FATAL_HINT "Press a key or button to start again."
/* the time to let go of keys before the wait (microseconds) */
#define RELEASE_US 500000u
/* yes / no */
#define YES 1u
#define NO 0u
/* one (unsigned) */
#define ONE 1u

/* the cursor, on / off */
static uint32_t g_ui32_col = 0;
static uint32_t g_ui32_row = 0;
static uint32_t g_ui32_on = NO;
/* the palette was set */
static uint32_t g_ui32_ready = NO;
/* the CPU waits here for the restart it asked for */
static volatile uint32_t g_ui32_halt = YES;

/* the frame buffer (through the cache: it writes through to the SDRAM) */
static uint8_t *frame(void)
{
/* local variables */
    uint8_t *pui8_frame;

/* start values */
    pui8_frame = (uint8_t *)FB0_BASE;
    return pui8_frame;
}

/* the text screen's palette, frame buffer 0 shown and cleared */
static void con_setup(void)
{
    pal_set(C_BACK, RGB_BACK);
    pal_set(C_TEXT, RGB_TEXT);
/* the title's colour */
    pal_set(C_TITLE, RGB_TITLE);
    memset(frame(), C_BACK, SCR_BYTES);
    IO_REG(R_VBASE) = FB0_BASE;
    shot_frame(FB0_BASE);
/* from the top */
    g_ui32_col = 0;
    g_ui32_row = 0;
    g_ui32_ready = YES;
}

/* one character of the font at a pixel place (top left) of a 320-pixel-wide picture, in two colours */
static void draw_glyph(uint8_t *pui8_frame, uint32_t ui32_px, uint32_t ui32_py, char c_char, uint8_t ui8_fg, uint8_t ui8_bg)
{
/* local variables */
    const uint8_t *pui8_glyph;
    uint8_t *pui8_dst;
    uint32_t ui32_y;
/* the row and column, the row's pixels */
    uint32_t ui32_x;
    uint8_t ui8_bits;

/* start values */
    pui8_glyph = &g_aui8_font[((uint32_t)(uint8_t)c_char % FONT_CHARS) * CHAR_H];
    pui8_dst = pui8_frame + (ui32_py * SCR_W) + ui32_px;
    ui32_y = 0;
/* the rows, left pixel first */
    ui32_x = 0;
    ui8_bits = 0;
    for (ui32_y = 0; ui32_y < CHAR_H; ui32_y++)
    {
/* the row of the character */
        ui8_bits = pui8_glyph[ui32_y];
        for (ui32_x = 0; ui32_x < CHAR_W; ui32_x++)
        {
            pui8_dst[ui32_x] = ((ui8_bits & (FONT_LEFT >> ui32_x)) != 0) ? ui8_fg : ui8_bg;
        }
/* the next row */
        pui8_dst += SCR_W;
    }
}

/* one character at a place of the text screen */
static void draw_char(uint32_t ui32_col, uint32_t ui32_row, char c_char, uint8_t ui8_colour)
{
    draw_glyph(frame(), ui32_col * CHAR_W, ui32_row * CHAR_H, c_char, ui8_colour, (uint8_t)C_BACK);
}

/* the next line; the screen moves up when the cursor was on the last line */
static void new_line(void)
{
    g_ui32_col = 0;
    g_ui32_row++;
/* scrolled by one line of characters */
    if (g_ui32_row >= CON_ROWS)
    {
        memmove(frame(), frame() + (CHAR_H * SCR_W), (CON_ROWS - ONE) * CHAR_H * SCR_W);
        memset(frame() + ((CON_ROWS - ONE) * CHAR_H * SCR_W), C_BACK, CHAR_H * SCR_W);
/* the cursor stays on the last line */
        g_ui32_row = CON_ROWS - ONE;
    }
}

/* a character on the text screen, in a colour */
static void put_colour(char c_char, uint8_t ui8_colour)
{
    if (g_ui32_ready == NO)
    {
        con_setup();
    }
/* line ends, tabs, characters */
    if (c_char == CHAR_NL)
    {
        new_line();
    }
    else if (c_char == CHAR_CR)
    {
/* a carriage return: back to the line's start */
        g_ui32_col = 0;
    }
    else if (c_char == CHAR_BS)
    {
        if (g_ui32_col > 0)
        {
/* a backspace: one column back */
            g_ui32_col--;
        }
    }
/* a tab: to the next tab stop */
    else if (c_char == CHAR_TAB)
    {
        g_ui32_col = (g_ui32_col + TAB_W) & ~(TAB_W - ONE);
    }
    else
    {
/* a character */
        draw_char(g_ui32_col, g_ui32_row, c_char, ui8_colour);
/* the cursor moves on */
        g_ui32_col++;
    }
/* a long line goes on in the next one */
    if (g_ui32_col >= CON_COLS)
    {
        new_line();
    }
}

/* a character on the text screen (while it is on) */
void con_putc(char c_char)
{
    if (g_ui32_on == YES)
    {
        put_colour(c_char, (uint8_t)C_TEXT);
    }
}

/* a string on the text screen */
void con_puts(const char *pc_text)
{
    while (*pc_text != '\0')
    {
        con_putc(*pc_text);
/* the next character */
        pc_text++;
    }
}

/* the text screen on (start-up) / off (the game's picture runs) */
void con_enable(uint32_t ui32_on)
{
    g_ui32_on = ui32_on;
}

/* the text screen is on (the game's picture does not run yet) */
uint32_t con_is_on(void)
{
/* local variables */
    uint32_t ui32_on;

/* start values */
    ui32_on = g_ui32_on;
    return ui32_on;
}

/* the text screen's picture (lq_load.c draws its bar into it): set up if nothing was written yet */
uint8_t *con_frame(void)
{
    if (g_ui32_ready == NO)
    {
        con_setup();
    }
    return frame();
}

/* a text in the font at a pixel place of any 320-pixel-wide picture (the loading bar's line) */
void con_text(uint8_t *pui8_frame, uint32_t ui32_px, uint32_t ui32_py, const char *pc_text, uint8_t ui8_fg, uint8_t ui8_bg)
{
    while ((*pc_text != '\0') && ((ui32_px + CHAR_W) <= SCR_W))
    {
        draw_glyph(pui8_frame, ui32_px, ui32_py, *pc_text, ui8_fg, ui8_bg);
/* the next character */
        ui32_px += CHAR_W;
        pc_text++;
    }
}

/* anything held: a key, a joystick or pad button */
static uint32_t anything_pressed(void)
{
/* local variables */
    uint32_t ui32_held;

/* start values */
    ui32_held = NO;
/* keys, the joysticks' and pads' buttons */
    if ((IO_REG(R_KEYS) != 0) || ((IO_REG(R_JOYS) & ((JOY_MASK << JOYS_DB9_2_SHIFT) | JOY_MASK)) != 0) ||
        ((IO_REG(R_PADS) & ((PAD_MASK << PADS_PAD2_SHIFT) | PAD_MASK)) != 0))
    {
        ui32_held = YES;
    }
/* held or not */
    return ui32_held;
}

/* the error screen: the message, then wait for a key or button, then the program starts again */
void con_fatal(const char *pc_text)
{
/* local variables */
    uint64_t ui64_until;
    const char *pc_title;

/* start values */
    ui64_until = 0;
    pc_title = FATAL_TITLE;
/* no more interrupts: the sound stops */
    ints_off();
    IO_REG(R_TICK) = TICK_CLEAR;
    con_setup();
/* the title in its colour, the message, the hint */
    g_ui32_on = YES;
    put_colour(CHAR_NL, (uint8_t)C_TITLE);
    while (*pc_title != '\0')
    {
/* in the title's colour */
        put_colour(*pc_title, (uint8_t)C_TITLE);
        pc_title++;
    }
    con_puts("\n\n");
/* the message */
    con_puts(pc_text);
/* how to go on */
    con_puts("\n\n");
    con_puts(FATAL_HINT);
/* the keys that were held let go first, then a new press */
    ui64_until = time_us() + RELEASE_US;
    while ((time_us() < ui64_until) || (anything_pressed() == YES))
    {
    }
    while (anything_pressed() == NO)
    {
    }
/* the CPU starts again from the boot ROM */
    IO_REG(R_CTRL) = CTRL_RESTART;
    while (g_ui32_halt == YES)
    {
    }
}
