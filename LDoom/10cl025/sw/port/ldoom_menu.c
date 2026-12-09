/* ldoom_menu.c -- LDoom: the LDoom menu (opened with a pad's Mode, Start + A, or Home) */
/* */
/* A list of Doom's cheat codes with what they do, and a few things a pad has no button for. */
/* Choosing an entry types its code for Doom, as a player at the PC's keyboard would: */
/* TAB         automap                   IDDQD       god mode (on / off shown) */
/* IDKFA       weapons, ammo, keys       IDFA        weapons and ammo */
/* IDSPISPOPD  no clipping (Doom; Doom II: IDCLIP; on / off shown) */
/* IDDT        full map (the automap opens first)      IDBEHOLDx   a power-up (Left / Right: which) */
/* IDCHOPPERS  chainsaw                  IDCLEVxx    warp to a level (Left / Right: which) */
/* IDMUSxx     music of a level          IDMYPOS     position */
/* F6 / F9     quick save / quick load   and back to the game */
/* Up / Down choose, Left / Right change a value, B (A, C, Enter) applies, Start / Esc / Mode go */
/* back. The game is paused while the menu is open. The codes work in a game only (Doom's own */
/* rule): outside a game the menu says so. Drawn with Doom's own small font (the WAD's STCFN). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
/* Doom's headers */
#include "doomdef.h"
#include "doomstat.h"
#include "d_event.h"
#include "d_player.h"
#include "r_defs.h"
#include "w_wad.h"
#include "z_zone.h"
#include "hu_stuff.h"
#include "m_swap.h"
/* the port */
#include "ldoom.h"

/* the entries */
#define E_AUTOMAP 0
#define E_GOD 1
#define E_KFA 2
#define E_FA 3
#define E_CLIP 4
#define E_DT 5
#define E_BEHOLD 6
#define E_CHOPPERS 7
#define E_CLEV 8
#define E_MUS 9
#define E_MYPOS 10
#define E_QSAVE 11
#define E_QLOAD 12
#define E_CLOSE 13
#define ENTRIES 14
/* the box, the lines (pixels) */
#define BOX_X0 12
#define BOX_Y0 6
#define BOX_X1 308
#define BOX_Y1 194
#define TITLE_Y 11
#define LIST_Y 26
#define LINE_H 10
#define FOOT_Y 174
#define FOOT2_Y 184
/* the columns: cursor, code, what it does, its state */
#define COL_CURSOR 16
#define COL_CODE 26
#define COL_WHAT 108
#define COL_STATE 270
/* the background's darkening: a light level of the WAD's COLORMAP (0 bright .. 31 dark) */
#define DIM_LEVEL 22
#define COLORMAP_SIZE 256
/* the font: a space's width, upper case */
#define SPACE_W 4
#define FONT_CHARS HU_FONTSIZE
#define LOWER_TO_UPPER ('a' - 'A')
/* a patch's column: the end mark; the bytes before a post's pixels, after them */
#define POST_END 0xFFu
#define POST_HEAD 3
#define POST_TAIL 1
/* the font's red ramp in Doom's palette, and the grey ramp the chosen line is drawn in (two */
/* greys per red step: the font keeps its shading) */
#define RED_FIRST 176
#define RED_LAST 191
#define GREY_FIRST 80
#define GREY_STEP 2
/* the power-ups of IDBEHOLD */
#define POWERUPS 6
/* levels: Doom II's maps, the original's maps per episode; episodes by game */
#define MAPS_2 32
#define MAPS_1 9
#define EPISODES_SHARE 1
#define EPISODES_REG 3
#define EPISODES_RETAIL 4
/* music: Doom II's songs; the original's episodes with their own songs */
#define SONGS_2 32
#define SONG_EPISODES 3
/* a line's text */
#define TEXT_LEN 48
/* the Tab key starts the automap (am_map.c's AM_STARTKEY) */
#define KEY_AUTOMAP KEY_TAB
/* yes / no */
#define YES 1u
#define NO 0u
/* minus one */
#define MINUS_ONE (-1)
/* one */
#define ONE_I 1

/* the power-ups: their letter and name */
static const char g_ac_power_key[POWERUPS] = { 'v', 's', 'i', 'r', 'a', 'l' };
static const char *g_apc_power_name[POWERUPS] =
{
    "INVULNERABILITY", "BERSERK", "INVISIBILITY", "RADIATION SUIT", "COMPUTER MAP", "LIGHT GOGGLES"
};
/* the font's characters */
static patch_t *g_aps_font[FONT_CHARS];

/* open / closed */
uint32_t g_ui32_menu_open = NO;
/* the entry chosen, the values of the entries with one */
static int32_t g_i32_cur = 0;
static int32_t g_i32_power = 0;
static int32_t g_i32_level = 0;
/* the music cheat's song */
static int32_t g_i32_song = 0;
/* the menu paused the game */
static uint32_t g_ui32_paused = NO;
/* the font and colours are loaded; the darkening */
static uint32_t g_ui32_loaded = NO;
static const uint8_t *g_pui8_dim = NULL;

/* the font and the darkening table */
static void load(void)
{
/* local variables */
    char ac_name[TEXT_LEN];
    int32_t i32_index;

/* start values */
    i32_index = 0;
/* the font: STCFN033 ('!') .. STCFN095 ('_') */
    for (i32_index = 0; i32_index < FONT_CHARS; i32_index++)
    {
        snprintf(ac_name, sizeof(ac_name), "STCFN%.3ld", (long)(HU_FONTSTART + i32_index));
        g_aps_font[i32_index] = (patch_t *)W_CacheLumpName(ac_name, PU_STATIC);
    }
/* the darkening: a light level of the WAD's colour map */
    g_pui8_dim = (const uint8_t *)W_CacheLumpName("COLORMAP", PU_STATIC) + (DIM_LEVEL * COLORMAP_SIZE);
    g_ui32_loaded = YES;
}

/* a font pixel of the chosen line: the red ramp as the grey ramp */
static uint8_t whiten(uint8_t ui8_pixel)
{
/* local variables */
    uint8_t ui8_out;

/* start values */
    ui8_out = ui8_pixel;
    if ((ui8_pixel >= RED_FIRST) && (ui8_pixel <= RED_LAST))
    {
        ui8_out = (uint8_t)(GREY_FIRST + ((ui8_pixel - RED_FIRST) * GREY_STEP));
    }
/* the pixel */
    return ui8_out;
}

/* one character of the font at x, y (top left) into the frame; its width */
static int32_t draw_char(uint8_t *pui8_frame, int32_t i32_x, int32_t i32_y, char c_char, uint32_t ui32_white)
{
/* local variables */
    const patch_t *ps_patch;
    const uint8_t *pui8_col;
    int32_t i32_width;
/* the column, the row, a post's length */
    int32_t i32_col;
    int32_t i32_row;
    int32_t i32_len;
/* the pixel's place */
    int32_t i32_index;
    int32_t i32_px;
    int32_t i32_py;

/* start values */
    ps_patch = NULL;
    pui8_col = NULL;
    i32_width = SPACE_W;
/* nothing drawn yet */
    i32_col = 0;
    i32_row = 0;
    i32_len = 0;
/* the first pixel */
    i32_index = 0;
    i32_px = 0;
    i32_py = 0;
/* lower case as upper case */
    if ((c_char >= 'a') && (c_char <= 'z'))
    {
        c_char = (char)(c_char - LOWER_TO_UPPER);
    }
    if ((c_char >= HU_FONTSTART) && (c_char <= HU_FONTEND))
    {
/* the character's patch */
        ps_patch = g_aps_font[c_char - HU_FONTSTART];
        i32_width = SHORT(ps_patch->width);
/* column by column, post by post */
        for (i32_col = 0; i32_col < i32_width; i32_col++)
        {
            pui8_col = (const uint8_t *)ps_patch + LONG(ps_patch->columnofs[i32_col]);
            while (*pui8_col != POST_END)
            {
/* a post: its first row and its length */
                i32_row = pui8_col[0];
                i32_len = pui8_col[ONE_I];
                for (i32_index = 0; i32_index < i32_len; i32_index++)
                {
/* the pixel's place on the screen */
                    i32_px = i32_x + i32_col;
                    i32_py = i32_y + i32_row + i32_index;
                    if ((i32_px >= 0) && (i32_px < SCR_W) && (i32_py >= 0) && (i32_py < SCR_H))
                    {
/* the font's colour, or its grey ramp on the chosen line */
                        pui8_frame[(i32_py * SCR_W) + i32_px] = (ui32_white == YES) ? whiten(pui8_col[POST_HEAD + i32_index]) : pui8_col[POST_HEAD + i32_index];
                    }
                }
                pui8_col += POST_HEAD + i32_len + POST_TAIL;
            }
        }
    }
    return i32_width;
}

/* a text at x, y */
static void draw_text(uint8_t *pui8_frame, int32_t i32_x, int32_t i32_y, const char *pc_text, uint32_t ui32_white)
{
    while (*pc_text != '\0')
    {
        i32_x += draw_char(pui8_frame, i32_x, i32_y, *pc_text, ui32_white);
/* the next character */
        pc_text++;
    }
}

/* the original's episodes in this WAD */
static int32_t episodes(void)
{
/* local variables */
    int32_t i32_count;

/* start values */
    i32_count = EPISODES_REG;
    if (gamemode == shareware)
    {
        i32_count = EPISODES_SHARE;
    }
/* Ultimate Doom: four */
    else if (gamemode == retail)
    {
        i32_count = EPISODES_RETAIL;
    }
    return i32_count;
}

/* how many levels / songs there are to choose from */
static int32_t level_count(void)
{
/* local variables */
    int32_t i32_count;

/* start values */
    i32_count = (gamemode == commercial) ? MAPS_2 : (episodes() * MAPS_1);
    return i32_count;
}

/* songs to choose from (the original: the episodes with their own songs, the shareware's one) */
static int32_t song_count(void)
{
/* local variables */
    int32_t i32_count;

/* start values */
    i32_count = SONGS_2;
    if (gamemode != commercial)
    {
        i32_count = ((episodes() < SONG_EPISODES) ? episodes() : SONG_EPISODES) * MAPS_1;
    }
/* the count */
    return i32_count;
}

/* the two digits of a level / song number: Doom II "07", the original "E1M7" -> "17" */
static void level_digits(int32_t i32_index, char *pc_out, char *pc_name)
{
    if (gamemode == commercial)
    {
        snprintf(pc_out, TEXT_LEN, "%02ld", (long)(i32_index + ONE_I));
/* the map's name */
        snprintf(pc_name, TEXT_LEN, "MAP%02ld", (long)(i32_index + ONE_I));
    }
    else
    {
        snprintf(pc_out, TEXT_LEN, "%ld%ld", (long)((i32_index / MAPS_1) + ONE_I), (long)((i32_index % MAPS_1) + ONE_I));
/* episode and map */
        snprintf(pc_name, TEXT_LEN, "E%ldM%ld", (long)((i32_index / MAPS_1) + ONE_I), (long)((i32_index % MAPS_1) + ONE_I));
    }
}

/* an entry's code, what it does and its state */
static void entry_text(int32_t i32_entry, char *pc_code, char *pc_what, char *pc_state)
{
/* local variables */
    char ac_digits[TEXT_LEN];
    char ac_name[TEXT_LEN];
    uint32_t ui32_cheats;

/* start values */
    ac_digits[0] = '\0';
    ac_name[0] = '\0';
    ui32_cheats = (uint32_t)players[consoleplayer].cheats;
/* no state, code or text yet */
    pc_state[0] = '\0';
    pc_code[0] = '\0';
    pc_what[0] = '\0';
/* by the entry */
    switch (i32_entry)
    {
        case E_AUTOMAP: strcpy(pc_code, "TAB"); strcpy(pc_what, "AUTOMAP"); break;
        case E_GOD:
/* god mode */
            strcpy(pc_code, "IDDQD");
            strcpy(pc_what, "GOD MODE");
            strcpy(pc_state, ((ui32_cheats & CF_GODMODE) != 0) ? "ON" : "OFF");
/* weapons, ammunition, keys */
            break;
        case E_KFA: strcpy(pc_code, "IDKFA"); strcpy(pc_what, "WEAPONS AMMO AND KEYS"); break;
        case E_FA: strcpy(pc_code, "IDFA"); strcpy(pc_what, "WEAPONS AND AMMO"); break;
/* no clipping: Doom II has its own code */
        case E_CLIP:
            strcpy(pc_code, (gamemode == commercial) ? "IDCLIP" : "IDSPISPOPD");
            strcpy(pc_what, "NO CLIPPING");
/* on or off */
            strcpy(pc_state, ((ui32_cheats & CF_NOCLIP) != 0) ? "ON" : "OFF");
            break;
        case E_DT: strcpy(pc_code, "IDDT"); strcpy(pc_what, "FULL MAP"); break;
/* a power-up, chosen with Left / Right */
        case E_BEHOLD:
            snprintf(pc_code, TEXT_LEN, "IDBEHOLD%c", g_ac_power_key[g_i32_power] - LOWER_TO_UPPER);
            snprintf(pc_what, TEXT_LEN, "< %s >", g_apc_power_name[g_i32_power]);
/* the chainsaw */
            break;
        case E_CHOPPERS: strcpy(pc_code, "IDCHOPPERS"); strcpy(pc_what, "CHAINSAW"); break;
        case E_CLEV:
/* a level, chosen with Left / Right */
            level_digits(g_i32_level, ac_digits, ac_name);
            snprintf(pc_code, TEXT_LEN, "IDCLEV%s", ac_digits);
            snprintf(pc_what, TEXT_LEN, "< WARP TO %s >", ac_name);
/* a level's music, chosen with Left / Right */
            break;
        case E_MUS:
            level_digits(g_i32_song, ac_digits, ac_name);
/* the code with the level's digits */
            snprintf(pc_code, TEXT_LEN, "IDMUS%s", ac_digits);
            snprintf(pc_what, TEXT_LEN, "< MUSIC OF %s >", ac_name);
            break;
/* position, quick save and load */
        case E_MYPOS: strcpy(pc_code, "IDMYPOS"); strcpy(pc_what, "SHOW POSITION"); break;
        case E_QSAVE: strcpy(pc_code, "F6"); strcpy(pc_what, "QUICK SAVE"); break;
        case E_QLOAD: strcpy(pc_code, "F9"); strcpy(pc_what, "QUICK LOAD"); break;
/* back to the game */
        default: strcpy(pc_what, "BACK TO THE GAME"); break;
    }
}

/* a game runs: the codes work */
static uint32_t in_game(void)
{
/* local variables */
    uint32_t ui32_yes;

/* start values */
    ui32_yes = ((gamestate == GS_LEVEL) && !demoplayback) ? YES : NO;
    return ui32_yes;
}

/* the menu closed: the game goes on */
static void menu_close(void)
{
    g_ui32_menu_open = NO;
    if ((g_ui32_paused == YES) && paused)
    {
/* the game goes on */
        input_key(KEY_PAUSE);
    }
    g_ui32_paused = NO;
}

/* open it (the game pauses), or close it */
void menu_toggle(void)
{
    if (g_ui32_menu_open != NO)
    {
        menu_close();
    }
/* open: the font first */
    else
    {
        if (g_ui32_loaded == NO)
        {
            load();
        }
/* open */
        g_ui32_menu_open = YES;
/* pause a running game */
        g_ui32_paused = NO;
        if ((in_game() == YES) && !paused && !menuactive)
        {
            input_key(KEY_PAUSE);
/* the menu paused it */
            g_ui32_paused = YES;
        }
    }
}

/* a code typed for Doom */
static void type_code(const char *pc_code)
{
    while (*pc_code != '\0')
    {
        input_key((*pc_code >= 'A') && (*pc_code <= 'Z') ? (*pc_code + LOWER_TO_UPPER) : *pc_code);
/* the next letter */
        pc_code++;
    }
}

/* the chosen entry: the menu closes, its code goes to Doom */
static void apply(void)
{
/* local variables */
    char ac_code[TEXT_LEN];
    char ac_what[TEXT_LEN];
    char ac_state[TEXT_LEN];
/* the entry */
    int32_t i32_entry;

/* start values */
    i32_entry = g_i32_cur;
    entry_text(i32_entry, ac_code, ac_what, ac_state);
/* the codes need a game; the rest works anywhere */
    if ((i32_entry == E_CLOSE) || (i32_entry == E_QSAVE) || (i32_entry == E_QLOAD) || (in_game() == YES))
    {
        menu_close();
        if (i32_entry == E_AUTOMAP)
        {
/* the automap */
            input_key(KEY_AUTOMAP);
        }
        else if (i32_entry == E_QSAVE)
        {
            input_key(KEY_F6);
        }
/* quick load */
        else if (i32_entry == E_QLOAD)
        {
            input_key(KEY_F9);
        }
        else if (i32_entry != E_CLOSE)
        {
/* the full map is an automap code: the automap first */
            if ((i32_entry == E_DT) && !automapactive)
            {
                input_key(KEY_AUTOMAP);
            }
            type_code(ac_code);
        }
    }
}

/* a value one step on (Left / Right) */
static void change(int32_t i32_step)
{
    if (g_i32_cur == E_BEHOLD)
    {
        g_i32_power = (g_i32_power + i32_step + POWERUPS) % POWERUPS;
    }
/* a level */
    else if (g_i32_cur == E_CLEV)
    {
        g_i32_level = (g_i32_level + i32_step + level_count()) % level_count();
    }
    else if (g_i32_cur == E_MUS)
    {
/* a song */
        g_i32_song = (g_i32_song + i32_step + song_count()) % song_count();
    }
}

/* buttons newly pressed while the menu is open */
void menu_buttons(uint32_t ui32_pressed)
{
    if ((ui32_pressed & PAD_UP) != 0)
    {
        g_i32_cur = (g_i32_cur + ENTRIES - ONE_I) % ENTRIES;
    }
/* down */
    if ((ui32_pressed & PAD_DOWN) != 0)
    {
        g_i32_cur = (g_i32_cur + ONE_I) % ENTRIES;
    }
/* Left / Right change a value */
    if ((ui32_pressed & PAD_LEFT) != 0)
    {
        change(MINUS_ONE);
    }
    if ((ui32_pressed & PAD_RIGHT) != 0)
    {
/* right: the next value */
        change(ONE_I);
    }
/* apply, or back to the game */
    if ((ui32_pressed & (PAD_A | PAD_B | PAD_C)) != 0)
    {
        apply();
    }
    else if ((ui32_pressed & PAD_START) != 0)
    {
/* Start: back to the game */
        menu_close();
    }
}

/* a key on the keyboard while the menu is open */
void menu_key(int32_t i32_key)
{
    if (i32_key == KEY_UPARROW)
    {
        menu_buttons(PAD_UP);
    }
/* down */
    else if (i32_key == KEY_DOWNARROW)
    {
        menu_buttons(PAD_DOWN);
    }
    else if (i32_key == KEY_LEFTARROW)
    {
/* left */
        menu_buttons(PAD_LEFT);
    }
    else if (i32_key == KEY_RIGHTARROW)
    {
        menu_buttons(PAD_RIGHT);
    }
/* Enter: apply */
    else if (i32_key == KEY_ENTER)
    {
        menu_buttons(PAD_B);
    }
    else if ((i32_key == KEY_ESCAPE) || (i32_key == KEY_BACKSPACE))
    {
/* Esc, Backspace: back to the game */
        menu_buttons(PAD_START);
    }
}

/* the menu over a frame (320 x 200 bytes) */
void menu_draw(uint8_t *pui8_frame)
{
/* local variables */
    char ac_code[TEXT_LEN];
    char ac_what[TEXT_LEN];
    char ac_state[TEXT_LEN];
/* the column, the row */
    int32_t i32_x;
    int32_t i32_y;
    int32_t i32_entry;
/* a screen line */
    uint8_t *pui8_line;
    uint32_t ui32_white;

/* start values */
    i32_x = 0;
    i32_y = 0;
    i32_entry = 0;
/* no line yet */
    pui8_line = NULL;
    ui32_white = NO;
/* the box: the picture darkened */
    for (i32_y = BOX_Y0; i32_y < BOX_Y1; i32_y++)
    {
        pui8_line = pui8_frame + (i32_y * SCR_W);
        for (i32_x = BOX_X0; i32_x < BOX_X1; i32_x++)
        {
/* a pixel darker */
            pui8_line[i32_x] = g_pui8_dim[pui8_line[i32_x]];
        }
    }
    draw_text(pui8_frame, COL_CODE, TITLE_Y, "LDOOM MENU: CHEAT CODES", YES);
/* the entries; the chosen one in white with the cursor */
    for (i32_entry = 0; i32_entry < ENTRIES; i32_entry++)
    {
        entry_text(i32_entry, ac_code, ac_what, ac_state);
        ui32_white = (i32_entry == g_i32_cur) ? YES : NO;
/* the entry's line */
        i32_y = LIST_Y + (i32_entry * LINE_H);
        if (ui32_white == YES)
        {
            draw_text(pui8_frame, COL_CURSOR, i32_y, ">", YES);
        }
/* the code, what it does, its state */
        draw_text(pui8_frame, COL_CODE, i32_y, ac_code, ui32_white);
        draw_text(pui8_frame, COL_WHAT, i32_y, ac_what, ui32_white);
        draw_text(pui8_frame, COL_STATE, i32_y, ac_state, ui32_white);
    }
/* how to use it; outside a game: the codes wait for one */
    if (in_game() == YES)
    {
        draw_text(pui8_frame, COL_CODE, FOOT_Y, "B: APPLY   LEFT / RIGHT: CHANGE", NO);
    }
    else
    {
/* outside a game */
        draw_text(pui8_frame, COL_CODE, FOOT_Y, "THE CODES WORK IN A GAME ONLY", YES);
    }
    draw_text(pui8_frame, COL_CODE, FOOT2_Y, "START: BACK   KEYBOARD: TYPE THE CODES", NO);
}
