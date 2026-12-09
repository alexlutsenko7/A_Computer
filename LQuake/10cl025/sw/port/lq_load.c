/* lq_load.c -- LQuake: the loading bar */
/* */
/* While Quake II loads (its screen is off: cls.disable_screen, from the start until the first picture and */
/* under every "loading" plaque), the file layer counts the bytes that come from the card (load_bytes) and */
/* a bar is drawn now and then near the bottom of the picture on the screen: the text screen at the start, */
/* else the game's last frame. A loading is known by its map (the server's map name, "startup" for the */
/* start): when it ends (the first frame after it) its bytes are kept in the card file LIST_FILE, so the */
/* next loading of that map shows how far it is in per cent; a map loaded for the first time shows the */
/* megabytes read and a block that runs along the bar. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "client/client.h"
#include "lquake.h"

/* the card file with the loadings' sizes ("name bytes" per line) */
#define LIST_FILE "baseq2/lqload.txt"
/* loadings kept, a name's length, the file's largest size */
#define LIST_MAX 64u
#define KEY_LEN 40u
#define LIST_BYTES 4096u
/* the name of the start's loading */
#define KEY_STARTUP "startup"
/* a loading smaller than this is not kept; a size kept again when it differs by more than 1 / 2^CHANGE_SHIFT */
#define RECORD_MIN 1048576u
#define CHANGE_SHIFT 5u
/* the bar drawn at most this often (microseconds) */
#define DRAW_US 100000u
/* the bar's place and size; the text's line above it */
#define BAR_X 60u
#define BAR_W 200u
#define BAR_Y 222u
#define BAR_H 8u
#define TEXT_Y 202u
#define CHAR_W 8u
#define TEXT_LEN 32u
/* the block of an unknown loading: its width, how far it moves per step of bytes */
#define RUN_W 40u
#define RUN_STEP_BYTES 262144u
#define RUN_STEP_PX 8u
/* the colours (0xRRGGBB): text and frame, the bar, the background */
#define RGB_TEXT 0xFFFFFFu
#define RGB_BAR 0xE0A020u
#define RGB_BACK 0x000000u
/* per cent; bytes per megabyte, tenths */
#define PER_CENT 100u
#define MB_BYTES 1048576u
#define TENTHS 10u
/* the number in a line of the list */
#define DEC_BASE 10
/* yes / no; one (unsigned) */
#define YES 1u
#define NO 0u
#define ONE 1u

/* the loadings' names and sizes, how many, read from the card once */
static char g_aac_key[LIST_MAX][KEY_LEN];
static uint32_t g_aui32_total[LIST_MAX];
static uint32_t g_ui32_count = 0;
static uint32_t g_ui32_listed = NO;
/* the list's text */
static char g_ac_list[LIST_BYTES + ONE];
/* the loading under way: on / off, its bytes, on the text screen, its name and size (0: not known) */
static uint32_t g_ui32_active = NO;
static uint32_t g_ui32_bytes = 0;
static uint32_t g_ui32_con = NO;
static char g_ac_key[KEY_LEN];
static uint32_t g_ui32_total = 0;
/* the bar drawn last */
static uint64_t g_ui64_drawn = 0;

/* the list from the card (once): "name bytes" per line */
static void list_read(void)
{
/* local variables */
    int32_t i32_len;
    char *pc_line;
    char *pc_next;
    char *pc_space;

/* start values */
    i32_len = 0;
    pc_line = NULL;
    pc_next = NULL;
    pc_space = NULL;
    g_ui32_listed = YES;
    g_ui32_count = 0;
    i32_len = file_get(LIST_FILE, g_ac_list, LIST_BYTES);
    if (i32_len > 0)
    {
        g_ac_list[i32_len] = '\0';
        pc_line = g_ac_list;
/* line by line */
        while ((pc_line != NULL) && (*pc_line != '\0') && (g_ui32_count < LIST_MAX))
        {
            pc_next = strchr(pc_line, '\n');
            if (pc_next != NULL)
            {
                *pc_next = '\0';
                pc_next++;
            }
/* the name, a space, the bytes */
            pc_space = strchr(pc_line, ' ');
            if ((pc_space != NULL) && (pc_space != pc_line) && ((uint32_t)(pc_space - pc_line) < KEY_LEN))
            {
                *pc_space = '\0';
                strcpy(g_aac_key[g_ui32_count], pc_line);
                g_aui32_total[g_ui32_count] = (uint32_t)strtoul(pc_space + ONE, NULL, DEC_BASE);
                g_ui32_count++;
            }
            pc_line = pc_next;
        }
    }
}

/* the list to the card */
static void list_write(void)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_len;

/* start values */
    ui32_index = 0;
    ui32_len = 0;
    for (ui32_index = 0; ui32_index < g_ui32_count; ui32_index++)
    {
        ui32_len += (uint32_t)snprintf(g_ac_list + ui32_len, LIST_BYTES - ui32_len, "%s %lu\n", g_aac_key[ui32_index],
                                       (unsigned long)g_aui32_total[ui32_index]);
    }
    (void)file_put(LIST_FILE, g_ac_list, ui32_len);
}

/* a loading's place in the list, or LIST_MAX */
static uint32_t list_find(const char *pc_key)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_found;

/* start values */
    ui32_index = 0;
    ui32_found = LIST_MAX;
    for (ui32_index = 0; (ui32_index < g_ui32_count) && (ui32_found == LIST_MAX); ui32_index++)
    {
        if (strcmp(g_aac_key[ui32_index], pc_key) == 0)
        {
            ui32_found = ui32_index;
        }
    }
    return ui32_found;
}

/* the name of the loading under way: the start, or the server's map (empty while not known) */
static void current_key(char *pc_key)
{
    if (g_ui32_con == YES)
    {
        strcpy(pc_key, KEY_STARTUP);
    }
/* the map the server loads */
    else if (sv_map()[0] != '\0')
    {
        strncpy(pc_key, sv_map(), KEY_LEN - ONE);
        pc_key[KEY_LEN - ONE] = '\0';
    }
    else
    {
/* not known (yet) */
        pc_key[0] = '\0';
    }
}

/* the bar's size for the loading's name */
static void take_total(void)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = list_find(g_ac_key);
    g_ui32_total = 0;
    if ((g_ac_key[0] != '\0') && (ui32_index != LIST_MAX))
    {
        g_ui32_total = g_aui32_total[ui32_index];
    }
}

/* the loading's text and bar into the picture on the screen */
static void draw(void)
{
/* local variables */
    uint8_t *pui8_frame;
    char ac_text[TEXT_LEN];
    uint32_t ui32_x;
    uint32_t ui32_y;
/* the filled part: from, to */
    uint32_t ui32_from;
    uint32_t ui32_to;
/* the colours */
    uint8_t ui8_text;
    uint8_t ui8_bar;
    uint8_t ui8_back;

/* start values */
    pui8_frame = (g_ui32_con == YES) ? con_frame() : vid_shown();
    ui32_x = 0;
    ui32_y = 0;
    ui32_from = 0;
    ui32_to = 0;
/* the palette's nearest colours */
    ui8_text = pal_nearest(RGB_TEXT);
    ui8_bar = pal_nearest(RGB_BAR);
    ui8_back = pal_nearest(RGB_BACK);
/* known: per cent of the size kept; else the megabytes and a running block */
    if (g_ui32_total != 0u)
    {
        ui32_to = (uint32_t)(((uint64_t)g_ui32_bytes * BAR_W) / g_ui32_total);
        if (ui32_to > BAR_W)
        {
            ui32_to = BAR_W;
        }
        snprintf(ac_text, sizeof(ac_text), "LOADING %3lu %%", (unsigned long)((ui32_to * PER_CENT) / BAR_W));
    }
    else
    {
        ui32_from = ((g_ui32_bytes / RUN_STEP_BYTES) * RUN_STEP_PX) % (BAR_W - RUN_W);
        ui32_to = ui32_from + RUN_W;
/* the megabytes with one decimal */
        snprintf(ac_text, sizeof(ac_text), "LOADING %lu.%lu MB", (unsigned long)(g_ui32_bytes / MB_BYTES),
                 (unsigned long)(((g_ui32_bytes % MB_BYTES) * TENTHS) / MB_BYTES));
    }
/* the text's line cleared, the text in its middle */
    for (ui32_y = TEXT_Y; ui32_y < (BAR_Y - ONE); ui32_y++)
    {
        memset(pui8_frame + (ui32_y * SCR_W) + BAR_X, ui8_back, BAR_W);
    }
    con_text(pui8_frame, BAR_X + ((BAR_W - ((uint32_t)strlen(ac_text) * CHAR_W)) / 2u), TEXT_Y, ac_text, ui8_text, ui8_back);
/* the bar: a frame round it, the filled part, the rest */
    for (ui32_y = BAR_Y - ONE; ui32_y <= (BAR_Y + BAR_H); ui32_y++)
    {
        for (ui32_x = BAR_X - ONE; ui32_x <= (BAR_X + BAR_W); ui32_x++)
        {
            if ((ui32_y < BAR_Y) || (ui32_y == (BAR_Y + BAR_H)) || (ui32_x < BAR_X) || (ui32_x == (BAR_X + BAR_W)))
            {
/* the frame */
                pui8_frame[(ui32_y * SCR_W) + ui32_x] = ui8_text;
            }
            else
            {
/* inside: filled or not */
                pui8_frame[(ui32_y * SCR_W) + ui32_x] = (((ui32_x - BAR_X) >= ui32_from) && ((ui32_x - BAR_X) < ui32_to)) ? ui8_bar : ui8_back;
            }
        }
    }
}

/* the loading is over: its size kept (when large enough and new or changed) */
static void finish(void)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_old;
    uint32_t ui32_diff;

/* start values */
    ui32_index = list_find(g_ac_key);
    ui32_old = 0;
    ui32_diff = 0;
    g_ui32_active = NO;
    if ((g_ac_key[0] != '\0') && (g_ui32_bytes >= RECORD_MIN))
    {
/* a new name: a new line (while there is room) */
        if ((ui32_index == LIST_MAX) && (g_ui32_count < LIST_MAX))
        {
            ui32_index = g_ui32_count;
            strcpy(g_aac_key[ui32_index], g_ac_key);
            g_aui32_total[ui32_index] = 0;
            g_ui32_count++;
        }
        if (ui32_index != LIST_MAX)
        {
            ui32_old = g_aui32_total[ui32_index];
            ui32_diff = (ui32_old > g_ui32_bytes) ? (ui32_old - g_ui32_bytes) : (g_ui32_bytes - ui32_old);
/* changed noticeably: kept and written */
            if (ui32_diff > (ui32_old >> CHANGE_SHIFT))
            {
                g_aui32_total[ui32_index] = g_ui32_bytes;
                list_write();
            }
        }
    }
}

/* bytes that came from the card */
void load_bytes(uint32_t ui32_bytes)
{
/* local variables */
    char ac_key[KEY_LEN];
    uint32_t ui32_loading;
    uint64_t ui64_now;

/* start values */
    ac_key[0] = '\0';
    ui32_loading = ((cls.disable_screen != 0) || (con_is_on() == YES)) ? YES : NO;
    ui64_now = 0;
/* the screen is on again: a loading under way is over */
    if ((ui32_loading == NO) && (g_ui32_active == YES))
    {
        finish();
    }
    if (ui32_loading == YES)
    {
/* a new loading: its name, its size if kept */
        if (g_ui32_active == NO)
        {
            if (g_ui32_listed == NO)
            {
                list_read();
            }
            g_ui32_active = YES;
            g_ui32_bytes = 0;
            g_ui32_con = con_is_on();
/* drawn soon */
            g_ui64_drawn = 0;
            current_key(g_ac_key);
            take_total();
        }
/* counted; the name may come later (the server sets it while it loads) */
        g_ui32_bytes += ui32_bytes;
        current_key(ac_key);
        if (strcmp(ac_key, g_ac_key) != 0)
        {
            strcpy(g_ac_key, ac_key);
            take_total();
        }
/* the bar now and then */
        ui64_now = time_us();
        if ((ui64_now - g_ui64_drawn) >= DRAW_US)
        {
            g_ui64_drawn = ui64_now;
            draw();
        }
    }
}

/* a frame was handed to the video: the screen is on again */
void load_frame(void)
{
    if ((g_ui32_active == YES) && (cls.disable_screen == 0))
    {
        finish();
    }
}
