#!/usr/bin/env python3
"""mk_romhex.py LDOOM.BIN OUT.HEX -- the Doom program as the machine's ROM image (Intel hex from address 0,
placed at the ROM area + 0x1000 by AMenu's tools/mk_flash.py): a 16-byte header (magic "LDMB", length, the
sum of the program's 32-bit words, 0) and the program padded to whole words. The boot ROM (sw/boot/boot.c)
checks the header and copies the program to SDRAM address 0."""
import struct, sys
MAX = 0x100000 - 0x1000 - 16
prog = open(sys.argv[1], 'rb').read()
prog += b'\0' * (-len(prog) % 4)
if len(prog) > MAX:
    sys.exit('program too large: %d bytes' % len(prog))
total = sum(struct.unpack('<%dI' % (len(prog) // 4), prog)) & 0xFFFFFFFF
img = b'LDMB' + struct.pack('<III', len(prog), total, 0) + prog
with open(sys.argv[2], 'w', newline='\n') as f:
    seg = -1
    for a in range(0, len(img), 32):
        if a >> 16 != seg:
            seg = a >> 16
            rec = bytes([2, 0, 0, 4, seg >> 8, seg & 0xFF])
            f.write(':%s%02X\n' % (rec.hex().upper(), (-sum(rec)) & 0xFF))
        chunk = img[a:a + 32]
        rec = bytes([len(chunk), (a >> 8) & 0xFF, a & 0xFF, 0]) + chunk
        f.write(':%s%02X\n' % (rec.hex().upper(), (-sum(rec)) & 0xFF))
    f.write(':00000001FF\n')
print('%s: program %d bytes, sum %08X' % (sys.argv[2], len(prog), total))
