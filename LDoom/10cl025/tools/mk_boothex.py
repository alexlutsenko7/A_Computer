#!/usr/bin/env python3
"""mk_boothex.py BOOT.BIN OUT.HEX -- the boot ROM as $readmemh words (256 x 32 bits, little endian) for
rtl/dm_soc.v's 1 KB block RAM; the rest is 0."""
import struct, sys
WORDS = 256
data = open(sys.argv[1], 'rb').read()
if len(data) > WORDS * 4:
    sys.exit('boot ROM too large: %d bytes (1024 at most)' % len(data))
data = data.ljust(WORDS * 4, b'\0')
with open(sys.argv[2], 'w', newline='\n') as f:
    for i in range(WORDS):
        f.write('%08x\n' % struct.unpack_from('<I', data, i * 4)[0])
print('%s: %d bytes of 1024' % (sys.argv[2], len(data.rstrip(b'\0'))))
