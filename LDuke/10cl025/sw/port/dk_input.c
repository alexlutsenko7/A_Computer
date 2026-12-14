/* dk_input.c -- LDuke: the keyboard, the DB9 joysticks and the Mega Drive pads as the game's keys */
/* */
/* The game reads its keys as the DOS keyboard interrupt gave them: PC scan codes (set 1, 0xE0 before an */
/* extended key, +128 when the key is let go) through keyhandler() (Game/src/keyboard.c). input_poll */
/* compares the keyboard's report (R_KEYS: modifiers and three USB HID key codes) with the last one and */
/* sends every change. The joysticks and pads are keys too (Duke's own default keys): */
/*   Up / Down / Left / Right = arrows (walk, turn; choose in the menus) */
/*   B = Ctrl (fire; Enter in the menus), C = Space (open; Esc in the menus), A = A (jump), */
/*   X = Z (crouch), Y = ' (next weapon), Z = Shift (run), Start = Esc (the game's menu) */
/*   C held + Up / Down = Page Up / Page Down (look up / down; the view comes back when let go); C still opens */
/*   Mode, short = the LDuke menu (dk_menu.c); held 2 s = the machine menu (the FPGA does it) */
/* A DB9 joystick: the directions and its button (fire; Enter in the menus). While the ESP32's screen */
/* (OSD) is open, nothing goes to the game. */
#include <stdint.h>
#include <string.h>
/* the game's state (in a menu or not) */
#include "duke3d.h"
/* the port */
#include "lduke.h"

/* the report's modifiers byte and its bits (left Ctrl, Shift, Alt, GUI, then the right ones) */
#define MOD_SHIFT 24u
#define MOD_BITS 8u
/* the report's three key bytes */
#define KEYS_IN_REPORT 3u
#define BYTE_MASK 0xFFu
#define BYTE_BITS 8u
/* USB HID key codes: the first that is a key, the table's size; "no key" and "too many keys" */
#define HID_FIRST 0x04u
#define HID_TABLE 0x68u
#define HID_NONE 0x00u
#define HID_ROLLOVER 0x01u
/* a scan code: extended (0xE0 before it), its own byte, the release bit */
#define SC_EXT 0xE000u
#define SC_PREFIX 0xE0u
#define SC_CODE 0x7Fu
#define SC_RELEASE 0x80u
/* the scan codes the pads use */
#define SC_ESC 0x01u
#define SC_ENTER 0x1Cu
#define SC_LCTRL 0x1Du
#define SC_A 0x1Eu
#define SC_QUOTE 0x28u
#define SC_LSHIFT 0x2Au
#define SC_Z 0x2Cu
#define SC_SPACE 0x39u
#define SC_UP (SC_EXT | 0x48u)
#define SC_LEFT (SC_EXT | 0x4Bu)
#define SC_RIGHT (SC_EXT | 0x4Du)
#define SC_DOWN (SC_EXT | 0x50u)
/* Page Up / Page Down: the game's Look_Up / Look_Down */
#define SC_PGUP (SC_EXT | 0x49u)
#define SC_PGDN (SC_EXT | 0x51u)
/* the virtual keys of the controllers: one bit each */
#define VK_UP 0x0001u
#define VK_DOWN 0x0002u
#define VK_LEFT 0x0004u
#define VK_RIGHT 0x0008u
#define VK_FIRE 0x0010u
#define VK_OPEN 0x0020u
#define VK_JUMP 0x0040u
#define VK_CROUCH 0x0080u
#define VK_NEXT 0x0100u
#define VK_RUN 0x0200u
#define VK_ESC 0x0400u
#define VK_LOOK_UP 0x0800u
#define VK_LOOK_DOWN 0x1000u
#define VK_COUNT 13u
/* Mode held this long: the machine menu (the FPGA), not the LDuke menu (microseconds) */
#define MODE_LONG_US 2000000u
/* yes / no */
#define DK_YES 1u
#define DK_NO 0u

/* USB HID key code -> scan code (set 1; SC_EXT: extended); 0: no key */
static const uint16_t g_aui16_hid[HID_TABLE] =
{
/* 00 .. 03: none, roll-over, POST fail, undefined */
    0, 0, 0, 0,
/* 04 .. 1D: A .. Z */
    0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
    0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C,
/* 1E .. 27: 1 .. 9, 0 */
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,
/* 28 .. 38: Enter, Esc, Backspace, Tab, Space, - = [ ] \ (non-US #) ; ' ` , . / */
    0x1C, 0x01, 0x0E, 0x0F, 0x39, 0x0C, 0x0D, 0x1A, 0x1B, 0x2B, 0x2B, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35,
/* 39 .. 45: Caps Lock, F1 .. F12 */
    0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58,
/* 46 .. 48: Print Screen (the ESP32's), Scroll Lock, Pause (the game's own code 0x59) */
    0, 0x46, 0x59,
/* 49 .. 52: Insert, Home, Page Up, Delete, End, Page Down, Right, Left, Down, Up */
    SC_EXT | 0x52u, SC_EXT | 0x47u, SC_EXT | 0x49u, SC_EXT | 0x53u, SC_EXT | 0x4Fu, SC_EXT | 0x51u,
    SC_EXT | 0x4Du, SC_EXT | 0x4Bu, SC_EXT | 0x50u, SC_EXT | 0x48u,
/* 53 .. 63: Num Lock, keypad / * - + Enter 1 2 3 4 5 6 7 8 9 0 . */
    0x45, SC_EXT | 0x35u, 0x37, 0x4A, 0x4E, SC_EXT | 0x1Cu, 0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48,
    0x49, 0x52, 0x53,
/* 64 .. 67: non-US \, Application, Power, keypad = */
    0x56, 0, 0, 0
};
/* the modifiers in report bit order -> scan code */
static const uint16_t g_aui16_mod[MOD_BITS] =
{
    0x1D, 0x2A, 0x38, 0, SC_EXT | 0x1Du, 0x36, SC_EXT | 0x38u, 0
};
/* the virtual keys' scan codes: in the game, in the game's menus */
static const uint16_t g_aui16_vk_game[VK_COUNT] =
{
    SC_UP, SC_DOWN, SC_LEFT, SC_RIGHT, SC_LCTRL, SC_SPACE, SC_A, SC_Z, SC_QUOTE, SC_LSHIFT, SC_ESC, SC_PGUP, SC_PGDN
};
static const uint16_t g_aui16_vk_menu[VK_COUNT] =
{
    SC_UP, SC_DOWN, SC_LEFT, SC_RIGHT, SC_ENTER, SC_ESC, SC_ENTER, 0, 0, 0, SC_ESC, SC_UP, SC_DOWN
};

/* the last report's keys and modifiers */
static uint32_t g_aui32_last_keys[KEYS_IN_REPORT];
static uint32_t g_ui32_last_mods = 0;
/* the controllers' virtual keys held, and the scan code each was sent as */
static uint32_t g_ui32_vk_held = 0;
static uint16_t g_aui16_vk_sent[VK_COUNT];
/* the pads' buttons last time (both pads together), Mode's press time */
static uint32_t g_ui32_pads_last = 0;
static uint64_t g_ui64_mode_down = 0;
/* the game's handler (keyboard.c) */
void keyhandler(void);

/* one key event to the game */
void input_scancode(uint32_t ui32_code, uint32_t ui32_down)
{
/* local variables */
    uint32_t ui32_byte;

/* start values */
    ui32_byte = (ui32_code & SC_CODE) | ((ui32_down != DK_NO) ? 0u : SC_RELEASE);
    if (ui32_code != 0u)
    {
/* an extended key: its prefix first */
        if ((ui32_code & SC_EXT) == SC_EXT)
        {
            display_setkey(SC_PREFIX);
            keyhandler();
        }
        display_setkey(ui32_byte);
        keyhandler();
    }
}

/* a key code is in a report */
static uint32_t in_report(uint32_t ui32_key, const uint32_t *pui32_keys)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_found;

/* start values */
    ui32_index = 0;
    ui32_found = DK_NO;
    for (ui32_index = 0; ui32_index < KEYS_IN_REPORT; ui32_index++)
    {
        if (pui32_keys[ui32_index] == ui32_key)
        {
            ui32_found = DK_YES;
        }
    }
    return ui32_found;
}

/* the scan code of a HID key code (0: none) */
static uint32_t hid_code(uint32_t ui32_key)
{
/* local variables */
    uint32_t ui32_code;

/* start values */
    ui32_code = 0;
    if ((ui32_key >= HID_FIRST) && (ui32_key < HID_TABLE))
    {
        ui32_code = g_aui16_hid[ui32_key];
    }
    return ui32_code;
}

/* the keyboard: every change since the last report */
static void poll_keyboard(uint32_t ui32_report)
{
/* local variables */
    uint32_t aui32_keys[KEYS_IN_REPORT];
    uint32_t ui32_mods;
    uint32_t ui32_index;
    uint32_t ui32_bit;

/* start values */
    ui32_mods = ui32_report >> MOD_SHIFT;
    ui32_index = 0;
    ui32_bit = 0;
    for (ui32_index = 0; ui32_index < KEYS_IN_REPORT; ui32_index++)
    {
        aui32_keys[ui32_index] = (ui32_report >> (ui32_index * BYTE_BITS)) & BYTE_MASK;
    }
/* too many keys at once: the report says nothing new */
    if (in_report(HID_ROLLOVER, aui32_keys) == DK_NO)
    {
/* the modifiers */
        for (ui32_bit = 0; ui32_bit < MOD_BITS; ui32_bit++)
        {
            if (((ui32_mods ^ g_ui32_last_mods) & (1u << ui32_bit)) != 0u)
            {
                input_scancode(g_aui16_mod[ui32_bit], ((ui32_mods >> ui32_bit) & 1u));
            }
        }
/* keys let go, then keys pressed */
        for (ui32_index = 0; ui32_index < KEYS_IN_REPORT; ui32_index++)
        {
            if ((g_aui32_last_keys[ui32_index] != HID_NONE) && (in_report(g_aui32_last_keys[ui32_index], aui32_keys) == DK_NO))
            {
                input_scancode(hid_code(g_aui32_last_keys[ui32_index]), DK_NO);
            }
        }
        for (ui32_index = 0; ui32_index < KEYS_IN_REPORT; ui32_index++)
        {
            if ((aui32_keys[ui32_index] != HID_NONE) && (in_report(aui32_keys[ui32_index], g_aui32_last_keys) == DK_NO))
            {
                input_scancode(hid_code(aui32_keys[ui32_index]), DK_YES);
            }
        }
/* kept for the next time */
        memcpy(g_aui32_last_keys, aui32_keys, sizeof(g_aui32_last_keys));
        g_ui32_last_mods = ui32_mods;
    }
}

/* one pad's buttons (PAD_*) as virtual keys */
static uint32_t pad_keys(uint32_t ui32_pad)
{
/* local variables */
    uint32_t ui32_vk;

/* start values */
    ui32_vk = 0;
/* Up / Down: walk; with C held: look up / down */
    if ((ui32_pad & PAD_C) != 0u)
    {
        ui32_vk |= ((ui32_pad & PAD_UP) != 0u) ? VK_LOOK_UP : 0u;
        ui32_vk |= ((ui32_pad & PAD_DOWN) != 0u) ? VK_LOOK_DOWN : 0u;
    }
    else
    {
        ui32_vk |= ((ui32_pad & PAD_UP) != 0u) ? VK_UP : 0u;
        ui32_vk |= ((ui32_pad & PAD_DOWN) != 0u) ? VK_DOWN : 0u;
    }
    ui32_vk |= ((ui32_pad & PAD_LEFT) != 0u) ? VK_LEFT : 0u;
    ui32_vk |= ((ui32_pad & PAD_RIGHT) != 0u) ? VK_RIGHT : 0u;
/* the buttons */
    ui32_vk |= ((ui32_pad & PAD_B) != 0u) ? VK_FIRE : 0u;
    ui32_vk |= ((ui32_pad & PAD_C) != 0u) ? VK_OPEN : 0u;
    ui32_vk |= ((ui32_pad & PAD_A) != 0u) ? VK_JUMP : 0u;
    ui32_vk |= ((ui32_pad & PAD_X) != 0u) ? VK_CROUCH : 0u;
/* the six-button pad's other buttons, Start */
    ui32_vk |= ((ui32_pad & PAD_Y) != 0u) ? VK_NEXT : 0u;
    ui32_vk |= ((ui32_pad & PAD_Z) != 0u) ? VK_RUN : 0u;
    ui32_vk |= ((ui32_pad & PAD_START) != 0u) ? VK_ESC : 0u;
    return ui32_vk;
}

/* one DB9 joystick (JOY_*) as virtual keys */
static uint32_t joy_keys(uint32_t ui32_joy)
{
/* local variables */
    uint32_t ui32_vk;

/* start values */
    ui32_vk = 0;
    ui32_vk |= ((ui32_joy & JOY_UP) != 0u) ? VK_UP : 0u;
    ui32_vk |= ((ui32_joy & JOY_DOWN) != 0u) ? VK_DOWN : 0u;
    ui32_vk |= ((ui32_joy & JOY_LEFT) != 0u) ? VK_LEFT : 0u;
    ui32_vk |= ((ui32_joy & JOY_RIGHT) != 0u) ? VK_RIGHT : 0u;
    ui32_vk |= ((ui32_joy & JOY_FIRE) != 0u) ? VK_FIRE : 0u;
    return ui32_vk;
}

/* the virtual keys: every change sent (a key keeps the code it was pressed with, menu or not) */
static void send_vk(uint32_t ui32_vk)
{
/* local variables */
    const uint16_t *pui16_map;
    uint32_t ui32_index;
    uint32_t ui32_bit;

/* start values */
    pui16_map = ((ps[myconnectindex].gm & MODE_MENU) != 0) ? g_aui16_vk_menu : g_aui16_vk_game;
    ui32_index = 0;
    ui32_bit = 0;
    for (ui32_index = 0; ui32_index < VK_COUNT; ui32_index++)
    {
        ui32_bit = 1u << ui32_index;
        if (((ui32_vk & ui32_bit) != 0u) && ((g_ui32_vk_held & ui32_bit) == 0u))
        {
/* pressed */
            g_aui16_vk_sent[ui32_index] = pui16_map[ui32_index];
            input_scancode(g_aui16_vk_sent[ui32_index], DK_YES);
        }
        else if (((ui32_vk & ui32_bit) == 0u) && ((g_ui32_vk_held & ui32_bit) != 0u))
        {
/* let go */
            input_scancode(g_aui16_vk_sent[ui32_index], DK_NO);
        }
        else
        {
/* no change */
            ui32_bit = 0;
        }
    }
    g_ui32_vk_held = ui32_vk;
}

/* the keyboard, joysticks and pads */
void input_poll(void)
{
/* local variables */
    uint32_t ui32_pads;
    uint32_t ui32_joys;
    uint32_t ui32_both;
    uint32_t ui32_pressed;
    uint32_t ui32_vk;

/* start values */
    ui32_pads = IO_REG(R_PADS);
    ui32_joys = IO_REG(R_JOYS);
    ui32_both = (ui32_pads & PAD_MASK) | ((ui32_pads >> PADS_PAD2_SHIFT) & PAD_MASK);
    ui32_pressed = ui32_both & ~g_ui32_pads_last;
    ui32_vk = 0;
/* the ESP32's screen is open: the game gets nothing (keys held are let go) */
    if ((ui32_joys & JOYS_OSD) != 0u)
    {
        ui32_both = 0;
        ui32_pressed = 0;
        ui32_joys = 0;
    }
    else
    {
        poll_keyboard(IO_REG(R_KEYS));
    }
/* Mode: pressed = its time; let go before MODE_LONG_US = the LDuke menu */
    if ((ui32_pressed & PAD_MODE) != 0u)
    {
        g_ui64_mode_down = time_us();
    }
    if ((((g_ui32_pads_last & ~ui32_both) & PAD_MODE) != 0u) && ((time_us() - g_ui64_mode_down) < MODE_LONG_US))
    {
        menu_toggle();
    }
    g_ui32_pads_last = ui32_both;
/* the LDuke menu takes the buttons; the game's keys are let go */
    if (g_ui32_menu_open != DK_NO)
    {
        menu_buttons(ui32_pressed & ~PAD_MODE);
    }
    else
    {
/* the game's keys from the controllers (a chosen code is typed by _nextpage, one key a frame) */
        ui32_vk = pad_keys(ui32_both) | joy_keys(ui32_joys & JOY_MASK) | joy_keys((ui32_joys >> JOYS_DB9_2_SHIFT) & JOY_MASK);
    }
    send_vk(ui32_vk);
}
