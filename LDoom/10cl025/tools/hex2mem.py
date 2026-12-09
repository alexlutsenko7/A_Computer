#!/usr/bin/env python3
"""hex2mem.py IN.HEX OUT.MEM -- an Intel hex image (from address 0) as one hex byte per line ($readmemh), for
the flash model of the simulations; prints the length."""
import sys
data, base = bytearray(), 0
for line in open(sys.argv[1]):
    line = line.strip()
    if not line.startswith(':'):
        continue
    rec = bytes.fromhex(line[1:])
    n, a, t = rec[0], (rec[1] << 8) | rec[2], rec[3]
    if t == 4:
        base = ((rec[4] << 8) | rec[5]) << 16
    elif t == 0:
        end = base + a + n
        if len(data) < end:
            data.extend(b'\xFF' * (end - len(data)))
        data[base + a:end] = rec[4:4 + n]
open(sys.argv[2], 'w', newline='\n').write(''.join('%02x\n' % b for b in data))
print(len(data))
