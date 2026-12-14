#!/usr/bin/env python3
"""mk_simflash.py ROM.HEX OUT.BIN [area] -- an 8 MB flash image for the simulations: LDuke's info sector (tag
A5 5A C3 3C) at the ROM area (default 0x400000 = position 2) and the program image (lduke_rom.hex) 0x1000 above,
as the flash returns them over SPI."""
import sys
FLASH, OFF = 0x800000, 0x1000
area = int(sys.argv[3], 0) if len(sys.argv) > 3 else 0x400000
img = bytearray(b'\xFF' * FLASH)
img[area:area + 4] = bytes([0xA5, 0x5A, 0xC3, 0x3C])
base = 0
for line in open(sys.argv[1]):
    line = line.strip()
    if not line.startswith(':'):
        continue
    rec = bytes.fromhex(line[1:])
    n, a, t = rec[0], (rec[1] << 8) | rec[2], rec[3]
    if t == 4:
        base = ((rec[4] << 8) | rec[5]) << 16
    elif t == 0:
        img[area + OFF + base + a:area + OFF + base + a + n] = rec[4:4 + n]
open(sys.argv[2], 'wb').write(img)
print('%s: tag at 0x%06X' % (sys.argv[2], area))
