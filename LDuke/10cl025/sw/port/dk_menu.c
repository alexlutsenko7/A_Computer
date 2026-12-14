/* dk_menu.c -- LDuke: the pad menu (Mode, short): the game's cheat codes by choice */
/* */
/* A list of the game's cheat codes with what they do; choosing one closes the menu and types its code */
/* for the game ("dn" and the code's letters, one key a frame: the game reads one typed key at a time). */
/* On the keyboard the codes can be typed directly. The codes work only in a game (the game's own rule). Up / Down choose, Left / Right change the warp's */
/* episode and level, B (or A, C) applies, Start or Mode closes. The menu is drawn over the picture by */
/* dk_display.c's _nextpage with the font of the text screen, in the palette's darkest and brightest */
/* colours. */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
/* the port, the font */
#include "lduke.h"
#include "font8x16.h"

/* the entries */
#define ENTRIES 11u
/* the warp entry; its episodes and levels */
#define WARP_ENTRY 9u
#define EPISODES 4u
#define LEVELS 11u
/* the box: place, size, a line's height, a character's size */
#define BOX_X 16u
#define BOX_Y 4u
#define BOX_W 288u
#define LINE_H 16u
#define CHAR_W 8u
#define CHAR_H 16u
#define TEXT_X 32u
/* a line's text */
#define TEXT_LEN 40u
/* the font: characters, the left pixel */
#define FONT_CHARS 128u
#define FONT_LEFT 0x80u
/* palette entries, bytes of an entry, its green and blue */
#define PAL_ENTRIES 256u
#define PAL_RGB 3u
#define PAL_GREEN 1u
#define PAL_BLUE 2u
/* the typed keys: the queue's size, the scan codes of D, N, the digits and the letters */
#define QUEUE 24u
#define SC_D 0x20u
#define SC_N 0x31u
#define SC_F6 0x40u
#define SC_F9 0x43u
/* letters a .. z and digits 1 .. 9, 0 as scan codes */
#define LETTERS 26u
#define DIGIT_ONE 0x02u
#define DIGIT_ZERO 0x0Bu
#define DIGITS 10u
/* yes / no */
#define YES 1u
#define NO 0u

/* the entries: the text shown, the code typed after "dn" ("" = a key of its own) */
static const char *const g_apc_text[ENTRIES] =
{
    "God mode", "Everything", "Weapons", "Inventory", "Keys", "No clipping", "Third person view",
    "Whole map", "Steroids", "Warp", "Quick save / quick load"
};
static const char *const g_apc_code[ENTRIES] =
{
    "kroz", "stuff", "weapons", "items", "keys", "clip", "view", "showmap", "hyper", "scotty", ""
};
/* the scan codes of a .. z */
static const uint8_t g_aui8_letter[LETTERS] =
{
    0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
    0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C
};

/* open / closed, the chosen entry, the warp's episode and level (from 1), the quick choice (save / load) */
uint32_t g_ui32_menu_open = NO;
static uint32_t g_ui32_choice = 0;
static uint32_t g_ui32_episode = 1;
static uint32_t g_ui32_level = 1;
static uint32_t g_ui32_quick = 0;
/* the keys to type: scan codes, how many, the next; the last one is held down now */
static uint8_t g_aui8_queue[QUEUE];
static uint32_t g_ui32_queue_len = 0;
static uint32_t g_ui32_queue_next = 0;
static uint32_t g_ui32_queue_down = NO;

/* one key into the queue */
static void type_key(uint32_t ui32_code)
{
    if (g_ui32_queue_len < QUEUE)
    {
        g_aui8_queue[g_ui32_queue_len] = (uint8_t)ui32_code;
        g_ui32_queue_len++;
    }
}

/* the scan code of a digit */
static uint32_t digit_code(uint32_t ui32_digit)
{
    return (ui32_digit == 0u) ? DIGIT_ZERO : (DIGIT_ONE + ui32_digit - 1u);
}

/* a code typed: "dn", the letters, then (warp) the episode and the level's two digits */
static void type_code(uint32_t ui32_entry)
{
/* local variables */
    const char *pc_code;
    uint32_t ui32_index;

/* start values */
    pc_code = g_apc_code[ui32_entry];
    ui32_index = 0;
    g_ui32_queue_len = 0;
    g_ui32_queue_next = 0;
    if (pc_code[0] == '\0')
    {
/* quick save (F6) or quick load (F9) */
        type_key((g_ui32_quick == 0u) ? SC_F6 : SC_F9);
    }
    else
    {
        type_key(SC_D);
        type_key(SC_N);
        for (ui32_index = 0; pc_code[ui32_index] != '\0'; ui32_index++)
        {
            type_key(g_aui8_letter[(uint32_t)(pc_code[ui32_index] - 'a')]);
        }
/* the warp's digits */
        if (ui32_entry == WARP_ENTRY)
        {
            type_key(digit_code(g_ui32_episode));
            type_key(digit_code(g_ui32_level / DIGITS));
            type_key(digit_code(g_ui32_level % DIGITS));
        }
    }
}

/* one step of the typing (every input poll = every frame): a key down, then up in the next step */
void menu_type_step(void)
{
    if (g_ui32_queue_down != NO)
    {
        input_scancode(g_aui8_queue[g_ui32_queue_next], NO);
        g_ui32_queue_down = NO;
        g_ui32_queue_next++;
    }
    else if (g_ui32_queue_next < g_ui32_queue_len)
    {
        input_scancode(g_aui8_queue[g_ui32_queue_next], YES);
        g_ui32_queue_down = YES;
    }
    else
    {
/* the queue is done */
        g_ui32_queue_len = 0;
        g_ui32_queue_next = 0;
    }
}

/* open, or close */
void menu_toggle(void)
{
    g_ui32_menu_open = (g_ui32_menu_open == NO) ? YES : NO;
}

/* a value one up or down within 1 .. ui32_max (round) */
static uint32_t step(uint32_t ui32_value, uint32_t ui32_max, uint32_t ui32_up)
{
/* local variables */
    uint32_t ui32_new;

/* start values */
    ui32_new = ui32_value;
    if (ui32_up != NO)
    {
        ui32_new = (ui32_value >= ui32_max) ? 1u : (ui32_value + 1u);
    }
    else
    {
        ui32_new = (ui32_value <= 1u) ? ui32_max : (ui32_value - 1u);
    }
    return ui32_new;
}

/* the buttons newly pressed while the menu is open */
void menu_buttons(uint32_t ui32_pressed)
{
/* local variables */
    uint32_t ui32_up;

/* start values */
    ui32_up = ((ui32_pressed & PAD_RIGHT) != 0u) ? YES : NO;
    if ((ui32_pressed & PAD_UP) != 0u)
    {
        g_ui32_choice = (g_ui32_choice == 0u) ? (ENTRIES - 1u) : (g_ui32_choice - 1u);
    }
    if ((ui32_pressed & PAD_DOWN) != 0u)
    {
        g_ui32_choice = (g_ui32_choice + 1u) % ENTRIES;
    }
/* Left / Right: the warp's level (and episode after the last level), the quick choice */
    if ((ui32_pressed & (PAD_LEFT | PAD_RIGHT)) != 0u)
    {
        if (g_ui32_choice == WARP_ENTRY)
        {
            g_ui32_level = step(g_ui32_level, LEVELS, ui32_up);
            if (((ui32_up != NO) && (g_ui32_level == 1u)) || ((ui32_up == NO) && (g_ui32_level == LEVELS)))
            {
                g_ui32_episode = step(g_ui32_episode, EPISODES, ui32_up);
            }
        }
        if (g_ui32_choice == (ENTRIES - 1u))
        {
            g_ui32_quick ^= 1u;
        }
    }
/* apply: the menu closes, the code is typed */
    if ((ui32_pressed & (PAD_A | PAD_B | PAD_C)) != 0u)
    {
        g_ui32_menu_open = NO;
        type_code(g_ui32_choice);
    }
    if ((ui32_pressed & PAD_START) != 0u)
    {
        g_ui32_menu_open = NO;
    }
}

/* the palette entry nearest to a brightness (sum of red, green, blue) */
static uint8_t nearest(uint32_t ui32_want)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_sum;
    uint32_t ui32_dist;
    uint32_t ui32_best;
    uint32_t ui32_best_dist;

/* start values */
    ui32_index = 0;
    ui32_sum = 0;
    ui32_dist = 0;
    ui32_best = 0;
    ui32_best_dist = 0xFFFFFFFFu;
    for (ui32_index = 0; ui32_index < PAL_ENTRIES; ui32_index++)
    {
        ui32_sum = (uint32_t)g_aui8_palette[ui32_index * PAL_RGB] + g_aui8_palette[(ui32_index * PAL_RGB) + PAL_GREEN] +
                   g_aui8_palette[(ui32_index * PAL_RGB) + PAL_BLUE];
        ui32_dist = (ui32_sum > ui32_want) ? (ui32_sum - ui32_want) : (ui32_want - ui32_sum);
        if (ui32_dist < ui32_best_dist)
        {
            ui32_best_dist = ui32_dist;
            ui32_best = ui32_index;
        }
    }
    return (uint8_t)ui32_best;
}

/* a text at a place */
static void draw_text(uint8_t *pui8_frame, uint32_t ui32_x, uint32_t ui32_y, const char *pc_text, uint8_t ui8_colour)
{
/* local variables */
    uint32_t ui32_char;
    uint32_t ui32_row;
    uint32_t ui32_col;
    uint32_t ui32_bits;
    uint8_t *pui8_line;

/* start values */
    ui32_char = 0;
    ui32_row = 0;
    ui32_col = 0;
    ui32_bits = 0;
    pui8_line = NULL;
    for (ui32_char = 0; (pc_text[ui32_char] != '\0') && ((ui32_x + ((ui32_char + 1u) * CHAR_W)) <= SCR_W); ui32_char++)
    {
        for (ui32_row = 0; ui32_row < CHAR_H; ui32_row++)
        {
            ui32_bits = g_aui8_font[(((uint32_t)(uint8_t)pc_text[ui32_char] % FONT_CHARS) * CHAR_H) + ui32_row];
            pui8_line = pui8_frame + ((ui32_y + ui32_row) * SCR_W) + ui32_x + (ui32_char * CHAR_W);
/* the set pixels */
            for (ui32_col = 0; ui32_col < CHAR_W; ui32_col++)
            {
                if ((ui32_bits & (FONT_LEFT >> ui32_col)) != 0u)
                {
                    pui8_line[ui32_col] = ui8_colour;
                }
            }
        }
    }
}

/* the menu over the frame */
void menu_draw(uint8_t *pui8_frame)
{
/* local variables */
    char ac_line[TEXT_LEN];
    uint32_t ui32_index;
    uint32_t ui32_y;
    uint8_t ui8_dark;
    uint8_t ui8_light;
    uint8_t ui8_mid;

/* start values */
    ui32_index = 0;
    ui32_y = 0;
    ui8_dark = nearest(0);
    ui8_light = nearest(PAL_RGB * 63u);
    ui8_mid = nearest(PAL_RGB * 32u);
/* the box */
    for (ui32_y = BOX_Y; ui32_y < (BOX_Y + ((ENTRIES + 1u) * LINE_H)); ui32_y++)
    {
        memset(pui8_frame + (ui32_y * SCR_W) + BOX_X, ui8_dark, BOX_W);
    }
    draw_text(pui8_frame, TEXT_X, BOX_Y, "LDuke - cheat codes", ui8_mid);
/* the entries, the chosen one marked */
    for (ui32_index = 0; ui32_index < ENTRIES; ui32_index++)
    {
        if (ui32_index == WARP_ENTRY)
        {
            snprintf(ac_line, sizeof(ac_line), "%s  E%luL%lu", g_apc_text[ui32_index], (unsigned long)g_ui32_episode,
                     (unsigned long)g_ui32_level);
        }
        else if (ui32_index == (ENTRIES - 1u))
        {
            snprintf(ac_line, sizeof(ac_line), "%s", (g_ui32_quick == 0u) ? "Quick save" : "Quick load");
        }
        else
        {
            snprintf(ac_line, sizeof(ac_line), "%s", g_apc_text[ui32_index]);
        }
        ui32_y = BOX_Y + ((ui32_index + 1u) * LINE_H);
        draw_text(pui8_frame, TEXT_X, ui32_y, ac_line, (ui32_index == g_ui32_choice) ? ui8_light : ui8_mid);
        if (ui32_index == g_ui32_choice)
        {
            draw_text(pui8_frame, BOX_X, ui32_y, ">", ui8_light);
        }
    }
}
