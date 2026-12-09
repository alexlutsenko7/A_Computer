#!/usr/bin/env python3
# qwatch.py -- watch LQuake on the board through the ESP32 console (COM12): every round the file-request
# state and a few pieces of the program in the SDRAM compared with lquake.bin; stops after N rounds.
import subprocess, sys, re, time

BIN = '/mnt/c/work/My/AlteraZX/LQuake/10cl025/sw/build/lquake.bin'
# program offsets checked each round (code start, code middle, data)
SPOTS = [0x0, 0x1000, 0x40000, 0x80000, 0xC0000]
LEN = 0x20
ROUNDS = int(sys.argv[1]) if len(sys.argv) > 1 else 60

prog = open(BIN, 'rb').read()

def cmd(text, ms=1500):
    out = subprocess.run(['timeout', '25', 'powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                          r'C:\Users\Public\com12.ps1', '-cmd', text, '-ms', str(ms)],
                         capture_output=True, text=True, errors='replace').stdout
    return [l for l in out.replace('\r', '').split('\n') if l.startswith('loader:')]

def read(addr, n):
    data = bytearray()
    for l in cmd('quake mem %x %x' % (addr, n)):
        m = re.match(r'loader: ([0-9a-f]{8})((?: [0-9a-f]{2}){16})', l)
        if m:
            data += bytes(int(x, 16) for x in m.group(2).split())
    return bytes(data)

t0 = time.time()
for r in range(ROUNDS):
    stat = cmd('quake', 1200)
    bad = []
    for a in SPOTS:
        got = read(a, LEN)
        want = prog[a:a + LEN]
        if len(got) != LEN:
            bad.append('%x:noread' % a)
        elif got != want:
            bad.append('%x:%d bytes differ' % (a, sum(1 for x, y in zip(got, want) if x != y)))
    print('%6.1f s  %s  program: %s' % (time.time() - t0, stat[-1][8:] if stat else '(no answer)',
                                         'OK' if not bad else ' '.join(bad)), flush=True)
