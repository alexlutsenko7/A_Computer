#!/usr/bin/env python3
# mk_keymap.py -- LAmiga: writes rtl/am_keymap.hex, the table am_keyboard.v looks the USB keys up in:
# 256 entries, address = USB HID usage code (keyboard page), data = Amiga raw key code, FF = no Amiga key
# (F11, F12, Print Screen, Pause ... are the board's keys). The eight modifier keys come from the report's
# modifier byte and are not in the table (am_keyboard.v).
# Run in LAmiga/10cl025:  python3 tools/mk_keymap.py

import os

# the table's size and its "no key" value
TABLE_SIZE = 256
NO_KEY = 0xFF
# where the file goes, relative to this script's folder
OUT_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "rtl", "am_keymap.hex")

# USB HID usage codes of the first letter / digit and the Amiga codes of their rows
USB_A = 0x04
USB_1 = 0x1E
USB_KP1 = 0x59

# letters: USB a..z in order, Amiga code of each
LETTERS = {
    "a": 0x20, "b": 0x35, "c": 0x33, "d": 0x22, "e": 0x12, "f": 0x23, "g": 0x24, "h": 0x25, "i": 0x17,
    "j": 0x26, "k": 0x27, "l": 0x28, "m": 0x37, "n": 0x36, "o": 0x18, "p": 0x19, "q": 0x10, "r": 0x13,
    "s": 0x21, "t": 0x14, "u": 0x16, "v": 0x34, "w": 0x11, "x": 0x32, "y": 0x15, "z": 0x31,
}
# digits 1..9 then 0 (USB 0x1E..0x27) -> Amiga 0x01..0x0A
DIGITS = [0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A]
# keypad 1..9, 0 (USB 0x59..0x62)
KEYPAD = [0x1D, 0x1E, 0x1F, 0x2D, 0x2E, 0x2F, 0x3D, 0x3E, 0x3F, 0x0F]
# the other keys: USB code -> Amiga code
OTHERS = {
    0x28: 0x44,  # Enter -> Return
    0x29: 0x45,  # Esc
    0x2A: 0x41,  # Backspace
    0x2B: 0x42,  # Tab
    0x2C: 0x40,  # Space
    0x2D: 0x0B,  # -
    0x2E: 0x0C,  # =
    0x2F: 0x1A,  # [
    0x30: 0x1B,  # ]
    0x31: 0x0D,  # backslash
    0x32: 0x2B,  # non-US # (beside Return)
    0x33: 0x29,  # ;
    0x34: 0x2A,  # '
    0x35: 0x00,  # ` (left of 1)
    0x36: 0x38,  # ,
    0x37: 0x39,  # .
    0x38: 0x3A,  # /
    0x39: 0x62,  # Caps Lock (am_keyboard.v makes it a lock)
    0x3A: 0x50, 0x3B: 0x51, 0x3C: 0x52, 0x3D: 0x53, 0x3E: 0x54,  # F1..F5
    0x3F: 0x55, 0x40: 0x56, 0x41: 0x57, 0x42: 0x58, 0x43: 0x59,  # F6..F10
    0x4C: 0x46,  # Delete -> Del
    0x4D: 0x5F,  # End -> Help (the key beside Del, as on the Amiga's keyboard)
    0x4F: 0x4E,  # Right
    0x50: 0x4F,  # Left
    0x51: 0x4D,  # Down
    0x52: 0x4C,  # Up
    0x53: 0x5A,  # Num Lock -> keypad (
    0x47: 0x5B,  # Scroll Lock -> keypad )
    0x54: 0x5C,  # keypad /
    0x55: 0x5D,  # keypad *
    0x56: 0x4A,  # keypad -
    0x57: 0x5E,  # keypad +
    0x58: 0x43,  # keypad Enter
    0x63: 0x3C,  # keypad .
    0x64: 0x30,  # non-US backslash (left of Z)
    0x65: 0x67,  # Menu -> right Amiga
}


def build():
    """the table as a list of TABLE_SIZE codes"""
    table = [NO_KEY] * TABLE_SIZE
    # letters, digits, keypad digits
    for i, ch in enumerate(sorted(LETTERS)):
        table[USB_A + i] = LETTERS[ch]
    for i, code in enumerate(DIGITS):
        table[USB_1 + i] = code
    for i, code in enumerate(KEYPAD):
        table[USB_KP1 + i] = code
    # the rest
    for usb, code in OTHERS.items():
        table[usb] = code
    return table


def main():
    """write the hex file (one byte per line, $readmemh format)"""
    table = build()
    with open(OUT_FILE, "w") as f:
        for code in table:
            f.write("%02X\n" % code)
    print("written %s" % os.path.normpath(OUT_FILE))


if __name__ == "__main__":
    main()
