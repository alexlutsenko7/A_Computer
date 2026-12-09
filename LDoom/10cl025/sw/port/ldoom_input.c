/* ldoom_input.c -- LDoom: keyboard, joysticks and pads -> Doom's events */
/* */
/* Keyboard (USB, as the other machines: the last report = modifiers + three keys): every change */
/* is a key down / up for Doom. Ctrl = fire, Alt = strafe, Shift = run (Doom's own keys). F3, F12 */
/* and Print Screen belong to the ESP32 (Bluetooth menu, WAD list, screenshot): not given to */
/* Doom. Home opens the LDoom menu (ldoom_menu.c). While the ESP32's screen is open nothing goes */
/* to Doom (keys held are let go). */
/* */
/* Joysticks and pads, all four together (both DB9 sticks and both pads of the pad board): */
/* in the game */
/* Up / Down        forward / back           Left / Right   turn */
/* B, DB9 button    fire                     C              use (doors, switches) */
/* A                run (held)               X / Z          strafe left / right */
/* Y                next weapon              Start          Doom's menu (Esc) */
/* Mode, short      the LDoom menu: cheats, automap, warp, quick save / load */
/* Mode, 2 s        back to the machine menu (the FPGA does it, as in LNES / LMega) */
/* A 3-button pad has no Mode: Start + A opens the LDoom menu (Start alone is Esc when let go). */
/* In Doom's menus: the directions are the arrow keys, B / DB9 button = Enter, C = Backspace, */
/* Start = Esc; a yes / no question: B = yes, C = no. */
#include <stdint.h>
#include <string.h>
/* Doom's headers */
#include "doomdef.h"
#include "doomstat.h"
#include "d_event.h"
#include "d_main.h"
#include "d_player.h"
#include "d_items.h"
#include "g_game.h"
/* the port */
#include "ldoom.h"

/* the keyboard report: modifier byte, three keys */
#define REPORT_KEYS 3u
#define BYTE_BITS 8u
#define BYTE_MASK 0xFFu
#define MOD_SHIFT 24u
/* modifier bits: left / right Ctrl, Shift, Alt */
#define MOD_CTRL 0x11u
#define MOD_SHIFTS 0x22u
#define MOD_ALT 0x44u
/* USB key codes */
#define HID_A 0x04u
#define HID_Z 0x1Du
#define HID_1 0x1Eu
#define HID_9 0x26u
#define HID_0 0x27u
#define HID_ENTER 0x28u
#define HID_ESC 0x29u
#define HID_BACKSPACE 0x2Au
#define HID_TAB 0x2Bu
#define HID_SPACE 0x2Cu
#define HID_MINUS 0x2Du
#define HID_EQUALS 0x2Eu
#define HID_LBRACKET 0x2Fu
#define HID_RBRACKET 0x30u
#define HID_BACKSLASH 0x31u
#define HID_SEMICOLON 0x33u
#define HID_QUOTE 0x34u
#define HID_GRAVE 0x35u
#define HID_COMMA 0x36u
#define HID_PERIOD 0x37u
#define HID_SLASH 0x38u
#define HID_F1 0x3Au
#define HID_F2 0x3Bu
#define HID_F3 0x3Cu
#define HID_F4 0x3Du
#define HID_F5 0x3Eu
#define HID_F6 0x3Fu
#define HID_F7 0x40u
#define HID_F8 0x41u
#define HID_F9 0x42u
#define HID_F10 0x43u
#define HID_F11 0x44u
#define HID_F12 0x45u
#define HID_PAUSE 0x48u
#define HID_HOME 0x4Au
#define HID_RIGHT 0x4Fu
#define HID_LEFT 0x50u
#define HID_DOWN 0x51u
#define HID_UP 0x52u
#define HID_KP_MINUS 0x56u
#define HID_KP_PLUS 0x57u
#define HID_KP_ENTER 0x58u
/* Doom's key codes that its headers give as plain characters */
#define DK_SPACE ' '
/* Doom key codes: 256; none */
#define DOOM_KEYS 256
#define DK_NONE 0
/* Mode held shorter than this opens the LDoom menu (longer: the FPGA goes to the machine menu) */
#define MODE_MENU_US 2000000u
/* a weapon key stays down this long (Doom reads it when it builds the next tic) */
#define PULSE_US 60000u
/* the slots' keys: '1' + slot - 1 */
#define SLOT_KEY_BASE '0'
/* joystick axis values */
#define AXIS_NEG (-1)
#define AXIS_POS 1
/* yes / no */
#define YES 1u
#define NO 0u
/* one (unsigned) */
#define ONE 1u
/* one */
#define ONE_I 1

/* the weapons in the order the Y button goes through them, and their slots (number keys) */
static const int32_t g_ai32_cycle[] =
{
    wp_fist, wp_chainsaw, wp_pistol, wp_shotgun, wp_supershotgun, wp_chaingun, wp_missile, wp_plasma, wp_bfg
};
static const int32_t g_ai32_slot[] = { ONE_I, 2, 3, 4, 5, 6, 7, ONE_I, 3 };
/* the Doom keys this file holds down (from the keyboard and from the pads) */
static uint8_t g_aui8_kbd_down[DOOM_KEYS];
static uint8_t g_aui8_pad_down[DOOM_KEYS];
/* the keyboard's last report */
static uint32_t g_ui32_report = 0;
/* the pads' and sticks' last buttons (PAD_* bits, the sticks folded in), the event last posted */
static uint32_t g_ui32_buttons = 0;
static int32_t g_i32_joy_b = 0;
static int32_t g_i32_joy_x = 0;
/* its axes */
static int32_t g_i32_joy_y = 0;
/* Mode: when it went down; Start: A was pressed while it was held */
static uint64_t g_ui64_mode_t = 0;
static uint32_t g_ui32_start_combo = NO;
/* the ESP32's screen was open: the buttons held then are not new presses */
static uint32_t g_ui32_resync = NO;
/* the weapon key held down, and until when */
static int32_t g_i32_pulse_key = DK_NONE;
static uint64_t g_ui64_pulse_t = 0;

/* Doom's menu (m_menu.c) */
extern int messageToPrint;
extern boolean messageNeedsInput;
/* Doom's joystick buttons' meaning (g_game.c, from the settings) */
extern int joybfire;
extern int joybstrafe;
extern int joybuse;
/* run */
extern int joybspeed;
/* strafe keys (g_game.c, from the settings) */
extern int key_strafeleft;
extern int key_straferight;

/* one event for Doom */
static void post(evtype_t e_type, int32_t i32_d1, int32_t i32_d2, int32_t i32_d3)
{
/* local variables */
    event_t s_event;

/* start values */
    memset(&s_event, 0, sizeof(s_event));
    s_event.type = e_type;
    s_event.data1 = i32_d1;
/* the joystick's axes */
    s_event.data2 = i32_d2;
    s_event.data3 = i32_d3;
    D_PostEvent(&s_event);
}

/* one key press (down + up) */
void input_key(int32_t i32_key)
{
    post(ev_keydown, i32_key, 0, 0);
    post(ev_keyup, i32_key, 0, 0);
}

/* a USB key code -> Doom's key (DK_NONE: not for Doom) */
static int32_t doom_key(uint32_t ui32_hid)
{
/* local variables */
    int32_t i32_key;

/* start values */
    i32_key = DK_NONE;
/* letters, digits */
    if ((ui32_hid >= HID_A) && (ui32_hid <= HID_Z))
    {
        i32_key = (int32_t)('a' + (ui32_hid - HID_A));
    }
    else if ((ui32_hid >= HID_1) && (ui32_hid <= HID_9))
    {
/* 1 .. 9 */
        i32_key = (int32_t)('1' + (ui32_hid - HID_1));
    }
    else if ((ui32_hid >= HID_F1) && (ui32_hid <= HID_F10) && (ui32_hid != HID_F3))
    {
        i32_key = KEY_F1 + (int32_t)(ui32_hid - HID_F1);
    }
/* 0, Enter, Esc, Backspace, Tab, Space and the rest */
    else
    {
/* the other keys one by one */
        switch (ui32_hid)
        {
            case HID_0: i32_key = '0'; break;
            case HID_ENTER: i32_key = KEY_ENTER; break;
/* keypad Enter as Enter */
            case HID_KP_ENTER: i32_key = KEY_ENTER; break;
            case HID_ESC: i32_key = KEY_ESCAPE; break;
            case HID_BACKSPACE: i32_key = KEY_BACKSPACE; break;
/* Tab, Space, minus */
            case HID_TAB: i32_key = KEY_TAB; break;
            case HID_SPACE: i32_key = DK_SPACE; break;
            case HID_MINUS: i32_key = KEY_MINUS; break;
/* keypad minus / plus: the screen size */
            case HID_KP_MINUS: i32_key = KEY_MINUS; break;
            case HID_EQUALS: i32_key = KEY_EQUALS; break;
            case HID_KP_PLUS: i32_key = KEY_EQUALS; break;
/* brackets, backslash, semicolon */
            case HID_LBRACKET: i32_key = '['; break;
            case HID_RBRACKET: i32_key = ']'; break;
            case HID_BACKSLASH: i32_key = '\\'; break;
/* quote, accent, comma */
            case HID_SEMICOLON: i32_key = ';'; break;
            case HID_QUOTE: i32_key = '\''; break;
            case HID_GRAVE: i32_key = '`'; break;
/* period, slash, F11 */
            case HID_COMMA: i32_key = ','; break;
            case HID_PERIOD: i32_key = '.'; break;
            case HID_SLASH: i32_key = '/'; break;
/* Pause, the arrows */
            case HID_F11: i32_key = KEY_F11; break;
            case HID_PAUSE: i32_key = KEY_PAUSE; break;
            case HID_RIGHT: i32_key = KEY_RIGHTARROW; break;
/* left, down, up */
            case HID_LEFT: i32_key = KEY_LEFTARROW; break;
            case HID_DOWN: i32_key = KEY_DOWNARROW; break;
            case HID_UP: i32_key = KEY_UPARROW; break;
/* no Doom key */
            default: i32_key = DK_NONE; break;
        }
    }
    return i32_key;
}

/* a key held / not held by one source: Doom gets down / up only on a change */
static void hold(uint8_t *pui8_down, int32_t i32_key, uint32_t ui32_held)
{
    if ((i32_key > DK_NONE) && (i32_key < DOOM_KEYS))
    {
        if ((ui32_held == YES) && (pui8_down[i32_key] == 0))
        {
/* down */
            pui8_down[i32_key] = ONE;
            post(ev_keydown, i32_key, 0, 0);
        }
        else if ((ui32_held == NO) && (pui8_down[i32_key] != 0))
        {
/* up */
            pui8_down[i32_key] = 0;
            post(ev_keyup, i32_key, 0, 0);
        }
    }
}

/* every key of one source let go */
static void release_all(uint8_t *pui8_down)
{
/* local variables */
    int32_t i32_key;

/* start values */
    i32_key = 0;
    for (i32_key = 0; i32_key < DOOM_KEYS; i32_key++)
    {
        hold(pui8_down, i32_key, NO);
    }
}

/* the USB key is in the report */
static uint32_t in_report(uint32_t ui32_report, uint32_t ui32_hid)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_found;

/* start values */
    ui32_index = 0;
    ui32_found = NO;
/* the three key bytes */
    for (ui32_index = 0; ui32_index < REPORT_KEYS; ui32_index++)
    {
        if (((ui32_report >> (ui32_index * BYTE_BITS)) & BYTE_MASK) == ui32_hid)
        {
            ui32_found = YES;
        }
    }
/* in the report or not */
    return ui32_found;
}

/* the keyboard: the report's changes */
static void poll_keyboard(uint32_t ui32_report)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_hid;
    uint32_t ui32_mods;
/* the report before this one */
    uint32_t ui32_old;

/* start values */
    ui32_index = 0;
    ui32_hid = 0;
    ui32_mods = ui32_report >> MOD_SHIFT;
/* this report is the next one's old one */
    ui32_old = g_ui32_report;
    g_ui32_report = ui32_report;
/* the modifiers are Doom's fire, strafe and run keys */
    hold(g_aui8_kbd_down, KEY_RCTRL, ((ui32_mods & MOD_CTRL) != 0) ? YES : NO);
    hold(g_aui8_kbd_down, KEY_RALT, ((ui32_mods & MOD_ALT) != 0) ? YES : NO);
    hold(g_aui8_kbd_down, KEY_RSHIFT, ((ui32_mods & MOD_SHIFTS) != 0) ? YES : NO);
/* keys let go */
    for (ui32_index = 0; ui32_index < REPORT_KEYS; ui32_index++)
    {
        ui32_hid = (ui32_old >> (ui32_index * BYTE_BITS)) & BYTE_MASK;
        if ((ui32_hid != 0) && (in_report(ui32_report, ui32_hid) == NO))
        {
/* let go: up */
            hold(g_aui8_kbd_down, doom_key(ui32_hid), NO);
        }
    }
/* keys pressed; Home: the LDoom menu */
    for (ui32_index = 0; ui32_index < REPORT_KEYS; ui32_index++)
    {
        ui32_hid = (ui32_report >> (ui32_index * BYTE_BITS)) & BYTE_MASK;
        if ((ui32_hid != 0) && (in_report(ui32_old, ui32_hid) == NO))
        {
/* Home: the LDoom menu */
            if (ui32_hid == HID_HOME)
            {
                menu_toggle();
            }
            else if (g_ui32_menu_open != NO)
            {
/* keys go to the LDoom menu while it is open */
                menu_key(doom_key(ui32_hid));
            }
            else
            {
                hold(g_aui8_kbd_down, doom_key(ui32_hid), YES);
            }
        }
    }
}

/* all four controllers as one: PAD_* bits (the DB9 sticks' button = B) */
static uint32_t read_buttons(void)
{
/* local variables */
    uint32_t ui32_pads;
    uint32_t ui32_joys;
    uint32_t ui32_stick;
/* all buttons together */
    uint32_t ui32_buttons;

/* start values */
    ui32_pads = IO_REG(R_PADS);
    ui32_joys = IO_REG(R_JOYS);
    ui32_stick = (ui32_joys | (ui32_joys >> JOYS_DB9_2_SHIFT)) & JOY_MASK;
/* the two pads together */
    ui32_buttons = (ui32_pads | (ui32_pads >> PADS_PAD2_SHIFT)) & PAD_MASK;
/* the sticks' directions and button */
    if ((ui32_stick & JOY_UP) != 0)
    {
        ui32_buttons |= PAD_UP;
    }
    if ((ui32_stick & JOY_DOWN) != 0)
    {
/* down */
        ui32_buttons |= PAD_DOWN;
    }
    if ((ui32_stick & JOY_LEFT) != 0)
    {
        ui32_buttons |= PAD_LEFT;
    }
/* right */
    if ((ui32_stick & JOY_RIGHT) != 0)
    {
        ui32_buttons |= PAD_RIGHT;
    }
    if ((ui32_stick & JOY_FIRE) != 0)
    {
/* the button: fire (B) */
        ui32_buttons |= PAD_B;
    }
    return ui32_buttons;
}

/* the next weapon the player has (with ammunition) after the one in the hands: its slot key */
static int32_t next_weapon_key(void)
{
/* local variables */
    player_t *ps_player;
    int32_t i32_count;
    int32_t i32_now;
/* the steps through the order */
    int32_t i32_step;
    int32_t i32_index;
    int32_t i32_weapon;
/* the key */
    int32_t i32_key;

/* start values */
    ps_player = &players[consoleplayer];
    i32_count = (int32_t)(sizeof(g_ai32_cycle) / sizeof(g_ai32_cycle[0]));
    i32_now = 0;
/* nothing chosen yet */
    i32_step = 0;
    i32_index = 0;
    i32_weapon = 0;
/* the weapon's slot key */
    i32_key = DK_NONE;
/* where the weapon in the hands is in the order */
    for (i32_index = 0; i32_index < i32_count; i32_index++)
    {
        if (g_ai32_cycle[i32_index] == (int32_t)ps_player->readyweapon)
        {
            i32_now = i32_index;
        }
    }
/* the next one owned and loaded */
    for (i32_step = ONE_I; (i32_step < i32_count) && (i32_key == DK_NONE); i32_step++)
    {
        i32_weapon = g_ai32_cycle[(i32_now + i32_step) % i32_count];
        if (ps_player->weaponowned[i32_weapon] &&
/* owned, and with ammunition (the fist and chainsaw need none) */
            ((weaponinfo[i32_weapon].ammo == am_noammo) || (ps_player->ammo[weaponinfo[i32_weapon].ammo] > 0)))
        {
            i32_key = SLOT_KEY_BASE + g_ai32_slot[i32_weapon];
        }
    }
    return i32_key;
}

/* the controllers in Doom's menus: keys */
static void pads_as_keys(uint32_t ui32_buttons, uint32_t ui32_pressed)
{
/* local variables */
    uint32_t ui32_question;

/* start values: a yes / no question waits */
    ui32_question = ((messageToPrint != 0) && messageNeedsInput) ? YES : NO;
    hold(g_aui8_pad_down, KEY_UPARROW, ((ui32_buttons & PAD_UP) != 0) ? YES : NO);
    hold(g_aui8_pad_down, KEY_DOWNARROW, ((ui32_buttons & PAD_DOWN) != 0) ? YES : NO);
/* left / right change a setting */
    hold(g_aui8_pad_down, KEY_LEFTARROW, ((ui32_buttons & PAD_LEFT) != 0) ? YES : NO);
    hold(g_aui8_pad_down, KEY_RIGHTARROW, ((ui32_buttons & PAD_RIGHT) != 0) ? YES : NO);
    if ((ui32_pressed & PAD_B) != 0)
    {
/* yes, or Enter */
        input_key((ui32_question == YES) ? 'y' : KEY_ENTER);
    }
    if ((ui32_pressed & PAD_C) != 0)
    {
        input_key((ui32_question == YES) ? 'n' : KEY_BACKSPACE);
    }
}

/* the controllers in the game: Doom's joystick event, the strafe keys, the next weapon */
static void pads_in_game(uint32_t ui32_buttons, uint32_t ui32_pressed)
{
/* local variables */
    int32_t i32_x;
    int32_t i32_y;
    int32_t i32_b;

/* start values: the axes */
    i32_x = ((ui32_buttons & PAD_LEFT) != 0) ? AXIS_NEG : (((ui32_buttons & PAD_RIGHT) != 0) ? AXIS_POS : 0);
    i32_y = ((ui32_buttons & PAD_UP) != 0) ? AXIS_NEG : (((ui32_buttons & PAD_DOWN) != 0) ? AXIS_POS : 0);
    i32_b = 0;
/* the buttons in Doom's numbering (its settings say which is which) */
    if ((ui32_buttons & PAD_B) != 0)
    {
        i32_b |= ONE_I << joybfire;
    }
    if ((ui32_buttons & PAD_C) != 0)
    {
/* use */
        i32_b |= ONE_I << joybuse;
    }
    if ((ui32_buttons & PAD_A) != 0)
    {
        i32_b |= ONE_I << joybspeed;
    }
/* an event only when something changed */
    if ((i32_x != g_i32_joy_x) || (i32_y != g_i32_joy_y) || (i32_b != g_i32_joy_b))
    {
        g_i32_joy_x = i32_x;
        g_i32_joy_y = i32_y;
/* the buttons */
        g_i32_joy_b = i32_b;
        post(ev_joystick, i32_b, i32_x, i32_y);
    }
/* strafing on X / Z through Doom's strafe keys */
    hold(g_aui8_pad_down, key_strafeleft, ((ui32_buttons & PAD_X) != 0) ? YES : NO);
    hold(g_aui8_pad_down, key_straferight, ((ui32_buttons & PAD_Z) != 0) ? YES : NO);
/* Y: the next weapon's key, held for a moment */
    if (((ui32_pressed & PAD_Y) != 0) && (gamestate == GS_LEVEL) && (g_i32_pulse_key == DK_NONE))
    {
        g_i32_pulse_key = next_weapon_key();
        g_ui64_pulse_t = time_us() + PULSE_US;
/* down for a moment */
        hold(g_aui8_pad_down, g_i32_pulse_key, YES);
    }
}

/* the joystick event back to rest (a menu takes the controllers) */
static void joy_neutral(void)
{
    if ((g_i32_joy_x != 0) || (g_i32_joy_y != 0) || (g_i32_joy_b != 0))
    {
        g_i32_joy_x = 0;
/* at rest */
        g_i32_joy_y = 0;
        g_i32_joy_b = 0;
        post(ev_joystick, 0, 0, 0);
    }
}

/* the controllers: Mode / Start for the menus, then the game or Doom's menu */
static void poll_pads(uint32_t ui32_buttons)
{
/* local variables */
    uint32_t ui32_pressed;
    uint32_t ui32_released;
    uint64_t ui64_now;

/* start values */
    ui32_pressed = ui32_buttons & ~g_ui32_buttons;
    ui32_released = g_ui32_buttons & ~ui32_buttons;
    ui64_now = time_us();
/* the state for the next call */
    g_ui32_buttons = ui32_buttons;
/* Mode: a short press opens or closes the LDoom menu */
    if ((ui32_pressed & PAD_MODE) != 0)
    {
        g_ui64_mode_t = ui64_now;
    }
    if (((ui32_released & PAD_MODE) != 0) && ((ui64_now - g_ui64_mode_t) < MODE_MENU_US))
    {
/* Mode let go after a short press: the LDoom menu */
        menu_toggle();
        ui32_pressed &= ~PAD_MODE;
    }
/* Start + A (3-button pads): the LDoom menu; Start alone: Esc when it is let go */
    if (((ui32_buttons & PAD_START) != 0) && ((ui32_pressed & PAD_A) != 0))
    {
        g_ui32_start_combo = YES;
        menu_toggle();
/* A is not a game button now */
        ui32_pressed &= ~PAD_A;
    }
    if ((ui32_released & PAD_START) != 0)
    {
        if ((g_ui32_start_combo == NO) && (g_ui32_menu_open == NO))
        {
/* Start alone: Esc */
            input_key(KEY_ESCAPE);
        }
        else if ((g_ui32_start_combo == NO) && (g_ui32_menu_open != NO))
        {
            menu_buttons(PAD_START);
        }
/* the combination is over */
        g_ui32_start_combo = NO;
    }
    ui32_pressed &= ~PAD_START;
/* the LDoom menu has the controllers; then Doom's menu; then the game */
    if (g_ui32_menu_open != NO)
    {
        joy_neutral();
        release_all(g_aui8_pad_down);
/* its buttons */
        menu_buttons(ui32_pressed);
    }
    else if (menuactive)
    {
        joy_neutral();
/* the strafe keys let go */
        hold(g_aui8_pad_down, key_strafeleft, NO);
        hold(g_aui8_pad_down, key_straferight, NO);
        pads_as_keys(ui32_buttons, ui32_pressed);
    }
/* the game */
    else
    {
        hold(g_aui8_pad_down, KEY_UPARROW, NO);
        hold(g_aui8_pad_down, KEY_DOWNARROW, NO);
/* the arrow keys let go */
        hold(g_aui8_pad_down, KEY_LEFTARROW, NO);
        hold(g_aui8_pad_down, KEY_RIGHTARROW, NO);
        pads_in_game(ui32_buttons, ui32_pressed);
    }
}

/* the keyboard, joysticks and pads -> Doom's events (each frame and tic) */
void input_poll(void)
{
/* local variables */
    uint32_t ui32_report;

/* start values: the report read twice (it may change while read) */
    ui32_report = IO_REG(R_KEYS);
    while (ui32_report != IO_REG(R_KEYS))
    {
        ui32_report = IO_REG(R_KEYS);
    }
/* the weapon key's moment is over */
    if ((g_i32_pulse_key != DK_NONE) && (time_us() >= g_ui64_pulse_t))
    {
        hold(g_aui8_pad_down, g_i32_pulse_key, NO);
        g_i32_pulse_key = DK_NONE;
    }
/* the ESP32's screen is open: Doom gets nothing, keys held are let go */
    if ((IO_REG(R_JOYS) & JOYS_OSD) != 0)
    {
        release_all(g_aui8_kbd_down);
        release_all(g_aui8_pad_down);
/* the joystick at rest */
        joy_neutral();
        g_ui32_report = 0;
        g_ui32_resync = YES;
    }
/* back from the ESP32's screen: what is held now is the starting point */
    else if (g_ui32_resync == YES)
    {
        g_ui32_resync = NO;
        g_ui32_report = ui32_report;
/* the buttons held now */
        g_ui32_buttons = read_buttons();
        g_ui64_mode_t = 0;
        g_ui32_start_combo = ((g_ui32_buttons & PAD_START) != 0) ? YES : NO;
    }
/* the keys and the controllers */
    else
    {
        poll_keyboard(ui32_report);
        poll_pads(read_buttons());
    }
}
