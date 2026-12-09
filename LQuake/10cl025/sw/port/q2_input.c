/* q2_input.c -- LQuake: keyboard, joysticks and pads -> Quake II's key events */
/* */
/* Keyboard (USB: the last report = modifiers + three keys): every change is a key down / up for Quake II */
/* (Key_Event); Ctrl, Alt, Shift are its own keys. F3, F12 and Print Screen belong to the ESP32 (Bluetooth */
/* menu, its list, screenshot): not given to the game. While the ESP32's screen is open nothing goes to the */
/* game (keys held are let go). */
/* Joysticks and pads, all four together (both DB9 sticks and both pads of the pad board): */
/* in the game (Quake II's default keys) */
/*   Up / Down  forward / back (arrows)      Left / Right  turn (arrows) */
/*   B, DB9 button  attack (Ctrl)            C  jump (Space)            A  crouch (c) */
/*   X / Z  strafe left / right (, .)        Start  menu (Esc) */
/*   Y, short  next weapon (/, when let go)  Y, held 1 s  inventory (Tab) */
/*   Mode, short  the LQuake menu (lq_cheat.c: cheat commands)  Mode, 2 s  the machine menu (the FPGA does it) */
/* Home on the keyboard also opens / closes the LQuake menu; while it is open, keys and buttons go to it. */
/* in Quake II's menus and the console: the directions are the arrows, B = Enter, C = Esc, Start = Esc. */
#include <stdint.h>
#include <string.h>
#include "client/client.h"
#include "lquake.h"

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
#define HID_F3 0x3Cu
#define HID_F11 0x44u
#define HID_F12 0x45u
#define HID_PRINT 0x46u
#define HID_PAUSE 0x48u
#define HID_INSERT 0x49u
#define HID_HOME 0x4Au
#define HID_PGUP 0x4Bu
#define HID_DELETE 0x4Cu
#define HID_END 0x4Du
#define HID_PGDN 0x4Eu
#define HID_RIGHT 0x4Fu
#define HID_LEFT 0x50u
#define HID_DOWN 0x51u
#define HID_UP 0x52u
#define HID_KP_MINUS 0x56u
#define HID_KP_PLUS 0x57u
#define HID_KP_ENTER 0x58u
/* Quake II's keys: 256; none */
#define Q2_KEYS 256
#define QK_NONE 0
/* Mode held shorter than this opens the LQuake menu (longer: the FPGA goes to the machine menu) */
#define MODE_SHORT_US 2000000u
/* Y held this long is the inventory (shorter: the next weapon) */
#define Y_LONG_US 1000000u
/* the keys the pads give in the game */
#define QK_CROUCH 'c'
#define QK_STRAFE_L ','
#define QK_STRAFE_R '.'
#define QK_WEAPON '/'
/* yes / no */
#define YES 1u
#define NO 0u
#define ONE 1u

/* the keys this file holds down (from the keyboard and from the pads) */
static uint8_t g_aui8_kbd_down[Q2_KEYS];
static uint8_t g_aui8_pad_down[Q2_KEYS];
/* the keyboard's last report, the controllers' last buttons */
static uint32_t g_ui32_report = 0;
static uint32_t g_ui32_buttons = 0;
/* Mode: when it went down; Y: when it went down, its long press was done */
static uint64_t g_ui64_mode_t = 0;
static uint64_t g_ui64_y_t = 0;
static uint32_t g_ui32_y_long = NO;
/* the ESP32's screen was open */
static uint32_t g_ui32_resync = NO;

/* a USB key code -> Quake II's key (QK_NONE: not for the game) */
static int32_t q2_key(uint32_t ui32_hid)
{
/* local variables */
    int32_t i32_key;

/* start values */
    i32_key = QK_NONE;
/* letters, digits, F1 .. F11 (not F3) */
    if ((ui32_hid >= HID_A) && (ui32_hid <= HID_Z))
    {
        i32_key = (int32_t)('a' + (ui32_hid - HID_A));
    }
    else if ((ui32_hid >= HID_1) && (ui32_hid <= HID_9))
    {
        i32_key = (int32_t)('1' + (ui32_hid - HID_1));
    }
    else if ((ui32_hid >= HID_F1) && (ui32_hid <= HID_F11) && (ui32_hid != HID_F3))
    {
        i32_key = K_F1 + (int32_t)(ui32_hid - HID_F1);
    }
    else
    {
/* the other keys one by one */
        switch (ui32_hid)
        {
            case HID_0: i32_key = '0'; break;
            case HID_ENTER: i32_key = K_ENTER; break;
            case HID_KP_ENTER: i32_key = K_KP_ENTER; break;
/* Esc, Backspace, Tab, Space */
            case HID_ESC: i32_key = K_ESCAPE; break;
            case HID_BACKSPACE: i32_key = K_BACKSPACE; break;
            case HID_TAB: i32_key = K_TAB; break;
            case HID_SPACE: i32_key = K_SPACE; break;
/* the punctuation */
            case HID_MINUS: i32_key = '-'; break;
            case HID_EQUALS: i32_key = '='; break;
            case HID_LBRACKET: i32_key = '['; break;
            case HID_RBRACKET: i32_key = ']'; break;
            case HID_BACKSLASH: i32_key = '\\'; break;
            case HID_SEMICOLON: i32_key = ';'; break;
            case HID_QUOTE: i32_key = '\''; break;
/* the console key */
            case HID_GRAVE: i32_key = '`'; break;
            case HID_COMMA: i32_key = ','; break;
            case HID_PERIOD: i32_key = '.'; break;
            case HID_SLASH: i32_key = '/'; break;
/* the keypad's minus / plus */
            case HID_KP_MINUS: i32_key = K_KP_MINUS; break;
            case HID_KP_PLUS: i32_key = K_KP_PLUS; break;
/* the editing keys */
            case HID_PAUSE: i32_key = K_PAUSE; break;
            case HID_INSERT: i32_key = K_INS; break;
            case HID_HOME: i32_key = K_HOME; break;
            case HID_PGUP: i32_key = K_PGUP; break;
            case HID_DELETE: i32_key = K_DEL; break;
            case HID_END: i32_key = K_END; break;
            case HID_PGDN: i32_key = K_PGDN; break;
/* the arrows */
            case HID_RIGHT: i32_key = K_RIGHTARROW; break;
            case HID_LEFT: i32_key = K_LEFTARROW; break;
            case HID_DOWN: i32_key = K_DOWNARROW; break;
            case HID_UP: i32_key = K_UPARROW; break;
/* F12, Print Screen, F3: the ESP32's */
            default: i32_key = QK_NONE; break;
        }
    }
    return i32_key;
}

/* a key held / not held by one source: the game gets down / up only on a change */
static void hold(uint8_t *pui8_down, int32_t i32_key, uint32_t ui32_held)
{
    if ((i32_key > QK_NONE) && (i32_key < Q2_KEYS))
    {
        if ((ui32_held == YES) && (pui8_down[i32_key] == 0))
        {
/* down */
            pui8_down[i32_key] = ONE;
            Key_Event(i32_key, true, (unsigned)Sys_Milliseconds());
        }
        else if ((ui32_held == NO) && (pui8_down[i32_key] != 0))
        {
/* up */
            pui8_down[i32_key] = 0;
            Key_Event(i32_key, false, (unsigned)Sys_Milliseconds());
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
    for (i32_key = 0; i32_key < Q2_KEYS; i32_key++)
    {
        hold(pui8_down, i32_key, NO);
    }
}

/* a key pressed and let go */
static void tap(int32_t i32_key)
{
    Key_Event(i32_key, true, (unsigned)Sys_Milliseconds());
    Key_Event(i32_key, false, (unsigned)Sys_Milliseconds());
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
    return ui32_found;
}

/* the keyboard: the report's changes */
static void poll_keyboard(uint32_t ui32_report)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_hid;
    uint32_t ui32_mods;
    uint32_t ui32_old;

/* start values */
    ui32_index = 0;
    ui32_hid = 0;
    ui32_mods = ui32_report >> MOD_SHIFT;
    ui32_old = g_ui32_report;
    g_ui32_report = ui32_report;
/* the modifiers (none while the LQuake menu is open) */
    if (g_ui32_cheat_open == YES)
    {
        ui32_mods = 0;
    }
    hold(g_aui8_kbd_down, K_CTRL, ((ui32_mods & MOD_CTRL) != 0) ? YES : NO);
    hold(g_aui8_kbd_down, K_ALT, ((ui32_mods & MOD_ALT) != 0) ? YES : NO);
    hold(g_aui8_kbd_down, K_SHIFT, ((ui32_mods & MOD_SHIFTS) != 0) ? YES : NO);
/* keys let go */
    for (ui32_index = 0; ui32_index < REPORT_KEYS; ui32_index++)
    {
        ui32_hid = (ui32_old >> (ui32_index * BYTE_BITS)) & BYTE_MASK;
        if ((ui32_hid != 0) && (in_report(ui32_report, ui32_hid) == NO))
        {
            hold(g_aui8_kbd_down, q2_key(ui32_hid), NO);
        }
    }
/* keys pressed */
    for (ui32_index = 0; ui32_index < REPORT_KEYS; ui32_index++)
    {
        ui32_hid = (ui32_report >> (ui32_index * BYTE_BITS)) & BYTE_MASK;
        if ((ui32_hid == 0) || (in_report(ui32_old, ui32_hid) == YES))
        {
/* not a new key */
        }
        else if (g_ui32_cheat_open == YES)
        {
            cheat_key(q2_key(ui32_hid));
        }
        else if ((q2_key(ui32_hid) == K_HOME) && (cls.key_dest == key_game))
        {
/* Home in the game: the LQuake menu; what is held is let go */
            cheat_toggle();
            release_all(g_aui8_kbd_down);
            release_all(g_aui8_pad_down);
        }
        else
        {
            hold(g_aui8_kbd_down, q2_key(ui32_hid), YES);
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
    uint32_t ui32_buttons;

/* start values */
    ui32_pads = IO_REG(R_PADS);
    ui32_joys = IO_REG(R_JOYS);
    ui32_stick = (ui32_joys | (ui32_joys >> JOYS_DB9_2_SHIFT)) & JOY_MASK;
    ui32_buttons = (ui32_pads | (ui32_pads >> PADS_PAD2_SHIFT)) & PAD_MASK;
/* the sticks' directions and button */
    if ((ui32_stick & JOY_UP) != 0)
    {
        ui32_buttons |= PAD_UP;
    }
    if ((ui32_stick & JOY_DOWN) != 0)
    {
        ui32_buttons |= PAD_DOWN;
    }
    if ((ui32_stick & JOY_LEFT) != 0)
    {
        ui32_buttons |= PAD_LEFT;
    }
    if ((ui32_stick & JOY_RIGHT) != 0)
    {
        ui32_buttons |= PAD_RIGHT;
    }
    if ((ui32_stick & JOY_FIRE) != 0)
    {
        ui32_buttons |= PAD_B;
    }
    return ui32_buttons;
}

/* the controllers: the game's keys, or the menus' */
static void poll_pads(uint32_t ui32_buttons)
{
/* local variables */
    uint32_t ui32_pressed;
    uint32_t ui32_released;
    uint32_t ui32_game;
    uint64_t ui64_now;

/* start values */
    ui32_pressed = ui32_buttons & ~g_ui32_buttons;
    ui32_released = g_ui32_buttons & ~ui32_buttons;
    ui32_game = ((cls.key_dest == key_game) && (g_ui32_cheat_open == NO)) ? YES : NO;
    ui64_now = time_us();
    g_ui32_buttons = ui32_buttons;
/* the LQuake menu open: it takes the buttons; Mode closes it (when let go after a short press) */
    if (g_ui32_cheat_open == YES)
    {
        release_all(g_aui8_pad_down);
        cheat_buttons(ui32_pressed & ~PAD_MODE);
        ui32_pressed = 0;
    }
/* the directions: the arrows (the game turns and walks with them, Quake II's menus move) */
    hold(g_aui8_pad_down, K_UPARROW, ((g_ui32_cheat_open == NO) && ((ui32_buttons & PAD_UP) != 0)) ? YES : NO);
    hold(g_aui8_pad_down, K_DOWNARROW, ((g_ui32_cheat_open == NO) && ((ui32_buttons & PAD_DOWN) != 0)) ? YES : NO);
    hold(g_aui8_pad_down, K_LEFTARROW, ((g_ui32_cheat_open == NO) && ((ui32_buttons & PAD_LEFT) != 0)) ? YES : NO);
    hold(g_aui8_pad_down, K_RIGHTARROW, ((g_ui32_cheat_open == NO) && ((ui32_buttons & PAD_RIGHT) != 0)) ? YES : NO);
/* the game's buttons, held */
    hold(g_aui8_pad_down, K_CTRL, ((ui32_game == YES) && ((ui32_buttons & PAD_B) != 0)) ? YES : NO);
    hold(g_aui8_pad_down, K_SPACE, ((ui32_game == YES) && ((ui32_buttons & PAD_C) != 0)) ? YES : NO);
    hold(g_aui8_pad_down, QK_CROUCH, ((ui32_game == YES) && ((ui32_buttons & PAD_A) != 0)) ? YES : NO);
    hold(g_aui8_pad_down, QK_STRAFE_L, ((ui32_game == YES) && ((ui32_buttons & PAD_X) != 0)) ? YES : NO);
    hold(g_aui8_pad_down, QK_STRAFE_R, ((ui32_game == YES) && ((ui32_buttons & PAD_Z) != 0)) ? YES : NO);
/* Y: held 1 s the inventory (once), let go sooner the next weapon */
    if ((ui32_pressed & PAD_Y) != 0)
    {
        g_ui64_y_t = ui64_now;
        g_ui32_y_long = NO;
    }
    if ((ui32_game == YES) && ((ui32_buttons & PAD_Y) != 0) && (g_ui32_y_long == NO) && ((ui64_now - g_ui64_y_t) >= Y_LONG_US))
    {
        g_ui32_y_long = YES;
        tap(K_TAB);
    }
    if ((ui32_game == YES) && ((ui32_released & PAD_Y) != 0) && (g_ui32_y_long == NO))
    {
/* the next weapon */
        tap(QK_WEAPON);
    }
/* the menus: B = Enter, C = Esc */
    if ((ui32_game == NO) && ((ui32_pressed & PAD_B) != 0))
    {
        tap(K_ENTER);
    }
    if ((ui32_game == NO) && ((ui32_pressed & PAD_C) != 0))
    {
        tap(K_ESCAPE);
    }
/* Start: Esc; Mode let go after a short press: the LQuake menu opens (in the game) or closes */
    if ((ui32_pressed & PAD_START) != 0)
    {
        tap(K_ESCAPE);
    }
    if (((ui32_buttons & PAD_MODE) != 0) && (g_ui64_mode_t == 0))
    {
        g_ui64_mode_t = ui64_now;
    }
    if ((ui32_released & PAD_MODE) != 0)
    {
        if (((ui64_now - g_ui64_mode_t) < MODE_SHORT_US) && ((ui32_game == YES) || (g_ui32_cheat_open == YES)))
        {
            cheat_toggle();
            release_all(g_aui8_pad_down);
        }
/* the next press is timed anew */
        g_ui64_mode_t = 0;
    }
}

/* the keyboard, joysticks and pads -> the game's key events (each frame) */
void q2_input_poll(void)
{
/* local variables */
    uint32_t ui32_report;

/* start values: the report read twice (it may change while read) */
    ui32_report = IO_REG(R_KEYS);
    while (ui32_report != IO_REG(R_KEYS))
    {
        ui32_report = IO_REG(R_KEYS);
    }
/* the ESP32's screen is open: the game gets nothing, keys held are let go */
    if ((IO_REG(R_JOYS) & JOYS_OSD) != 0)
    {
        release_all(g_aui8_kbd_down);
        release_all(g_aui8_pad_down);
        g_ui32_report = 0;
        g_ui32_resync = YES;
    }
/* back from the ESP32's screen: what is held now is the starting point */
    else if (g_ui32_resync == YES)
    {
        g_ui32_resync = NO;
        g_ui32_report = ui32_report;
        g_ui32_buttons = read_buttons();
        g_ui64_mode_t = 0;
    }
    else
    {
        poll_keyboard(ui32_report);
        poll_pads(read_buttons());
    }
}
