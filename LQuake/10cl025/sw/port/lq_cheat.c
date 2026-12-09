/* lq_cheat.c -- LQuake: the LQuake menu (Quake II's cheat commands), opened with a pad's Mode or Home */
/* */
/* Quake II's cheats are console commands (god, noclip, notarget, give ..., map ...), allowed in a */
/* single-player game. The menu lists them; choosing one closes the menu and puts the command into Quake */
/* II's command buffer as if typed in the console. Up / Down choose, Left / Right change a value (the item */
/* to give, the level), B (A, C, Enter) applies, Start / Esc / Mode closes. The game is paused while the */
/* menu is open (the cvar "paused", its plaque hidden). Opened only while a level runs. The menu is drawn */
/* over each frame in the 8 x 16 font (SWimp_EndFrame calls cheat_draw). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "client/client.h"
#include "lquake.h"

/* the entries */
#define E_GOD 0
#define E_NOCLIP 1
#define E_NOTARGET 2
#define E_ALL 3
#define E_WEAPONS 4
#define E_AMMO 5
#define E_HEALTH 6
#define E_ARMOR 7
#define E_ITEM 8
#define E_MAP 9
#define ENTRIES 10
/* the levels that may be in the game's paks (the full game's and the demo's) */
#define MAPS_ALL 42
/* a text line's length, a command's */
#define TEXT_LEN 48
#define CMD_LEN 64
/* the box: left, top, right, bottom; the lines: first, height; the text's left edge */
#define BOX_X0 8u
#define BOX_Y0 12u
#define BOX_X1 312u
#define BOX_Y1 228u
#define TITLE_Y 16u
#define LIST_Y 36u
#define LINE_H 16u
#define TEXT_X 16u
#define FOOT_Y 204u
/* the colours (0xRRGGBB): the box, the text, the chosen line, the title */
#define RGB_BOX 0x101010u
#define RGB_TEXT 0xB0B0B0u
#define RGB_CUR 0xFFFF40u
#define RGB_TITLE 0xFFFFFFu
/* yes / no; one */
#define YES 1u
#define NO 0u
#define ONE 1
#define MINUS_ONE (-1)

/* the entries' commands (the item / level entries add their name) and texts */
static const char *const g_apc_cmd[ENTRIES] =
{
    "god", "noclip", "notarget", "give all", "give weapons", "give ammo", "give health", "give armor", "give ", "map "
};
static const char *const g_apc_text[ENTRIES] =
{
    "GOD MODE (ON / OFF)", "WALK THROUGH WALLS", "MONSTERS IGNORE YOU", "GIVE EVERYTHING", "ALL WEAPONS",
    "FULL AMMUNITION", "FULL HEALTH", "FULL ARMOR", "GIVE: ", "GO TO LEVEL: "
};
/* the items for "give" (Quake II's pickup names) */
static const char *const g_apc_items[] =
{
    "Quad Damage", "Invulnerability", "Silencer", "Rebreather", "Environment Suit", "Adrenaline", "Bandolier",
    "Ammo Pack", "Power Shield", "Shotgun", "Super Shotgun", "Machinegun", "Chaingun", "Grenade Launcher",
    "Rocket Launcher", "HyperBlaster", "Railgun", "BFG10K"
};
static const char *const g_apc_maps[MAPS_ALL] =
{
    "base1", "base2", "base3", "train", "bunk1", "ware1", "ware2", "jail1", "jail2", "jail3", "jail4", "jail5",
    "security", "mintro", "mine1", "mine2", "mine3", "mine4", "fact1", "fact2", "fact3", "power1", "power2",
    "cool1", "waste1", "waste2", "waste3", "biggun", "hangar1", "hangar2", "lab", "command", "strike", "space",
    "city1", "city2", "city3", "boss1", "boss2", "demo1", "demo2", "demo3"
};

/* the items' count */
static const int32_t ITEMS = (int32_t)(sizeof(g_apc_items) / sizeof(g_apc_items[0]));
/* open / closed, the entry chosen, the item and level chosen */
uint32_t g_ui32_cheat_open = NO;
static int32_t g_i32_cur = 0;
static int32_t g_i32_item = 0;
static int32_t g_i32_map = 0;
/* the levels in the paks (looked up once), how many */
static int32_t g_ai32_maps[MAPS_ALL];
static int32_t g_i32_maps = 0;
static uint32_t g_ui32_looked = NO;
/* the menu paused the game */
static uint32_t g_ui32_paused = NO;

/* the levels the game's paks hold */
static void find_maps(void)
{
/* local variables */
    char ac_name[TEXT_LEN];
    int32_t i32_index;

/* start values */
    i32_index = 0;
    g_i32_maps = 0;
    for (i32_index = 0; i32_index < MAPS_ALL; i32_index++)
    {
        snprintf(ac_name, sizeof(ac_name), "maps/%s.bsp", g_apc_maps[i32_index]);
/* only its length asked for: nothing is read */
        if (FS_LoadFile(ac_name, NULL) > 0)
        {
            g_ai32_maps[g_i32_maps] = i32_index;
            g_i32_maps++;
        }
    }
    g_ui32_looked = YES;
}

/* the menu closed: the game goes on */
static void cheat_close(void)
{
    g_ui32_cheat_open = NO;
    if (g_ui32_paused == YES)
    {
/* the pause the menu made ends, its plaque comes back */
        Cvar_Set("paused", "0");
        Cvar_Set("scr_showpause", "1");
    }
    g_ui32_paused = NO;
}

/* open it (a level must run; the game pauses), or close it */
void cheat_toggle(void)
{
    if (g_ui32_cheat_open == YES)
    {
        cheat_close();
    }
    else if (cls.state == ca_active)
    {
        if (g_ui32_looked == NO)
        {
            find_maps();
        }
        g_ui32_cheat_open = YES;
/* pause a running game, without its plaque */
        g_ui32_paused = NO;
        if (Cvar_VariableValue("paused") == 0)
        {
            Cvar_Set("scr_showpause", "0");
            Cvar_Set("paused", "1");
            g_ui32_paused = YES;
        }
    }
    else
    {
/* no level runs: nothing to cheat in */
    }
}

/* the chosen entry's command into Quake II's command buffer, the menu closed */
static void apply(void)
{
/* local variables */
    char ac_cmd[CMD_LEN];

/* start values */
    snprintf(ac_cmd, sizeof(ac_cmd), "%s", g_apc_cmd[g_i32_cur]);
    if (g_i32_cur == E_ITEM)
    {
        snprintf(ac_cmd, sizeof(ac_cmd), "%s%s", g_apc_cmd[g_i32_cur], g_apc_items[g_i32_item]);
    }
    else if (g_i32_cur == E_MAP)
    {
/* a level of the paks (none: nothing) */
        ac_cmd[0] = '\0';
        if (g_i32_maps > 0)
        {
            snprintf(ac_cmd, sizeof(ac_cmd), "%s%s", g_apc_cmd[g_i32_cur], g_apc_maps[g_ai32_maps[g_i32_map]]);
        }
    }
    cheat_close();
    if (ac_cmd[0] != '\0')
    {
/* as if typed in the console */
        Cbuf_AddText(ac_cmd);
        Cbuf_AddText("\n");
    }
}

/* Left / Right: the item or the level */
static void change(int32_t i32_step)
{
    if (g_i32_cur == E_ITEM)
    {
        g_i32_item = (g_i32_item + i32_step + ITEMS) % ITEMS;
    }
    else if ((g_i32_cur == E_MAP) && (g_i32_maps > 0))
    {
/* the next level of the paks */
        g_i32_map = (g_i32_map + i32_step + g_i32_maps) % g_i32_maps;
    }
    else
    {
/* the other entries have no value */
    }
}

/* buttons newly pressed while the menu is open (PAD_* bits) */
void cheat_buttons(uint32_t ui32_pressed)
{
    if ((ui32_pressed & PAD_UP) != 0)
    {
        g_i32_cur = (g_i32_cur + ENTRIES - ONE) % ENTRIES;
    }
    if ((ui32_pressed & PAD_DOWN) != 0)
    {
/* down */
        g_i32_cur = (g_i32_cur + ONE) % ENTRIES;
    }
    if ((ui32_pressed & PAD_LEFT) != 0)
    {
        change(MINUS_ONE);
    }
    if ((ui32_pressed & PAD_RIGHT) != 0)
    {
/* right */
        change(ONE);
    }
    if ((ui32_pressed & (PAD_A | PAD_B | PAD_C)) != 0)
    {
        apply();
    }
    else if ((ui32_pressed & PAD_START) != 0)
    {
/* Start: back to the game */
        cheat_close();
    }
    else
    {
/* nothing else */
    }
}

/* a key pressed while the menu is open (Quake II's key numbers) */
void cheat_key(int32_t i32_key)
{
    if (i32_key == K_UPARROW)
    {
        cheat_buttons(PAD_UP);
    }
    else if (i32_key == K_DOWNARROW)
    {
/* down */
        cheat_buttons(PAD_DOWN);
    }
    else if (i32_key == K_LEFTARROW)
    {
        cheat_buttons(PAD_LEFT);
    }
    else if (i32_key == K_RIGHTARROW)
    {
/* right */
        cheat_buttons(PAD_RIGHT);
    }
    else if ((i32_key == K_ENTER) || (i32_key == K_KP_ENTER))
    {
        cheat_buttons(PAD_B);
    }
    else if ((i32_key == K_ESCAPE) || (i32_key == K_BACKSPACE) || (i32_key == K_HOME))
    {
/* Esc, Backspace, Home: back to the game */
        cheat_close();
    }
    else
    {
/* other keys do nothing here */
    }
}

/* the menu over the frame being drawn (320 x 240 bytes) */
void cheat_draw(uint8_t *pui8_frame)
{
/* local variables */
    char ac_line[TEXT_LEN];
    uint32_t ui32_y;
    int32_t i32_entry;
/* the colours */
    uint8_t ui8_box;
    uint8_t ui8_text;
    uint8_t ui8_cur;
    uint8_t ui8_title;

/* start values */
    ui32_y = 0;
    i32_entry = 0;
    ui8_box = pal_nearest(RGB_BOX);
    ui8_text = pal_nearest(RGB_TEXT);
/* the chosen line, the title */
    ui8_cur = pal_nearest(RGB_CUR);
    ui8_title = pal_nearest(RGB_TITLE);
    if (g_ui32_cheat_open == YES)
    {
/* the box */
        for (ui32_y = BOX_Y0; ui32_y < BOX_Y1; ui32_y++)
        {
            memset(pui8_frame + (ui32_y * SCR_W) + BOX_X0, ui8_box, BOX_X1 - BOX_X0);
        }
        con_text(pui8_frame, TEXT_X, TITLE_Y, "LQUAKE MENU: CHEATS", ui8_title, ui8_box);
/* the entries; the chosen one marked */
        for (i32_entry = 0; i32_entry < ENTRIES; i32_entry++)
        {
            if (i32_entry == E_ITEM)
            {
                snprintf(ac_line, sizeof(ac_line), "%c %s< %s >", (i32_entry == g_i32_cur) ? '>' : ' ', g_apc_text[i32_entry],
                         g_apc_items[g_i32_item]);
            }
            else if (i32_entry == E_MAP)
            {
/* the level, or none in the paks */
                snprintf(ac_line, sizeof(ac_line), "%c %s< %s >", (i32_entry == g_i32_cur) ? '>' : ' ', g_apc_text[i32_entry],
                         (g_i32_maps > 0) ? g_apc_maps[g_ai32_maps[g_i32_map]] : "-");
            }
            else
            {
                snprintf(ac_line, sizeof(ac_line), "%c %s", (i32_entry == g_i32_cur) ? '>' : ' ', g_apc_text[i32_entry]);
            }
            con_text(pui8_frame, TEXT_X, LIST_Y + ((uint32_t)i32_entry * LINE_H), ac_line,
                     (i32_entry == g_i32_cur) ? ui8_cur : ui8_text, ui8_box);
        }
        con_text(pui8_frame, TEXT_X, FOOT_Y, "B: APPLY  LEFT/RIGHT: CHANGE", ui8_text, ui8_box);
    }
}
