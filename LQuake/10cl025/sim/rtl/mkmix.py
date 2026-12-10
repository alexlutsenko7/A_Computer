# mkmix.py -- one command stream for lq_accel + lq_bus from the four unit logs (../../rtl/sim/*.txt):
# phases of blocks, spans, z spans and model spans, repeated. Lines: B addr byte (backdoor write),
# C unit hi lo (a command), S (wait until idle), W (wait until idle, before memory the units may still read), E addr byte (expected after the last S), X (check).
import sys
R = 'work/'
ROUNDS = int(sys.argv[1]) if len(sys.argv) > 1 else 3
CM_NEW = 0x1F00000
out = open('mix.txt', 'w')
shadow = {}
def poke(a, b):
    shadow[a] = b
    out.write('B %x %x\n' % (a, b))
def cmd(unit, kind, val, idx=0, extra=0):
    v = (kind << 62) | (unit << 60) | extra | (idx << 32) | (val & 0xFFFFFFFF)
    out.write('C %d %x %x\n' % (unit, v >> 32, v & 0xFFFFFFFF))
def expect(d):
    out.write('S\n')
    for a, b in d.items():
        out.write('E %x %x\n' % (a, b))
        shadow[a] = b
    out.write('X\n')

def groups(fn, endtag):
    g = []
    for l in open(R + fn):
        t = l.split()
        g.append(t)
        if t[0] == endtag:
            yield g
            g = []

# ---- the colormap and the textures (from the blocks log), the skins (from the model log) ----
cmap = None
tex = {}
for g in groups('blocks.txt', 'G'):
    for t in g:
        if t[0] == 'P' and t[1] == '9':
            cmap = int(t[2], 16)
        if t[0] == 'M':
            tex[int(t[1], 16)] = int(t[2], 16)
for a, b in tex.items():
    if cmap <= a < cmap + 16384:
        poke(CM_NEW + a - cmap, b)
    else:
        poke(a, b)
pcm = None
for g in groups('poly.txt', 'G'):
    for t in g:
        if t[0] == 'P' and t[1] == '13':
            pcm = int(t[2], 16)
        if t[0] == 'T':
            poke(int(t[1], 16), int(t[2], 16))
        if t[0] == 'C':
            off = int(t[1], 16) - pcm
            assert shadow.get(CM_NEW + off, int(t[2], 16)) == int(t[2], 16), 'colormaps differ'
            poke(CM_NEW + off, int(t[2], 16))
cmd(1, 1, CM_NEW, 9)
cmd(1, 0, 0)

blk = list(groups('blocks.txt', 'G'))
zsp = []
cur = None
for l in open(R + 'zspan.txt'):
    t = l.split()
    if t[0] in ('Z', 'Q'):
        cur = [t, []]
        zsp.append(cur)
    else:
        cur[1].append(t)
zsp = zsp[:-1]
ply = list(groups('poly.txt', 'G'))
# spans: by surface (a group starts at "P 3")
spn = []
for l in open(R + 'spans.txt'):
    t = l.split()
    if t[0] == 'P' and t[1] == '17':
        spn.append([])
    spn[-1].append(t)

NB, NS, NZ, NP = [int(x) for x in (sys.argv[2:6] if len(sys.argv) > 5 else (40, 60, 800, 150))]
flushes = 0
for r in range(ROUNDS):
    # blocks
    exp = {}
    for g in blk[r * NB:(r + 1) * NB]:
        out.write('W\n')
        for t in g:
            if t[0] == 'L':
                a, w = int(t[1], 16), int(t[2], 16)
                for q in range(4):
                    poke(a + q, (w >> (8 * q)) & 255)
        for t in g:
            if t[0] == 'P':
                v = int(t[2], 16)
                cmd(1, 1, CM_NEW if t[1] == '9' else v, int(t[1]))
            if t[0] == 'W':
                exp[int(t[1], 16)] = int(t[2], 16)
        cmd(1, 3, 0)
    expect(exp)
    # spans (surfaces)
    exp = {}
    for g in spn[r * NS:(r + 1) * NS]:
        out.write('W\n')
        for t in g:
            if t[0] == 'M':
                poke(int(t[1], 16), int(t[2], 16))
        for t in g:
            if t[0] == 'P':
                cmd(0, 1, int(t[2], 16), int(t[1]))
            if t[0] == 'S':
                u, v, c = int(t[1]), int(t[2]), int(t[3])
                cmd(0, 2, (c << 20) | (v << 10) | u)
            if t[0] == 'W':
                exp[int(t[1], 16)] = int(t[2], 16)
    expect(exp)
    # z spans
    exp = {}
    for z, ys in zsp[r * NZ:(r + 1) * NZ]:
        if z[0] == 'Q':
            # a span by place: the unit computes the address from the z buffer's place and width
            izi, st, zb, zw, v, u, n = int(z[1], 16), int(z[2], 16), int(z[3], 16), int(z[4]), int(z[5]), int(z[6]), int(z[7])
            cmd(3, 1, st, 0)
            cmd(3, 1, zb, 2)
            cmd(3, 1, zw, 3)
            cmd(3, 3, izi, 0, ((n << 17) | (v << 9) | u) << 32)
        else:
            izi, st, a, n = int(z[1], 16), int(z[2], 16), int(z[3], 16), int(z[4])
            cmd(3, 1, st, 0)
            cmd(3, 1, izi, 1)
            cmd(3, 2, a, 0, n << 32)
        for t in ys:
            a, v = int(t[1], 16), int(t[2], 16)
            exp[a] = v & 255
            exp[a + 1] = v >> 8
    expect(exp)
    # model spans
    exp = {}
    for g in ply[r * NP:(r + 1) * NP]:
        out.write('W\n')
        seen = set()
        changed = False
        for t in g:
            if t[0] == 'L':
                a, w = int(t[1], 16), int(t[2], 16)
                for q in range(4):
                    poke(a + q, (w >> (8 * q)) & 255)
            if t[0] == 'Z':
                a, v = int(t[1], 16), int(t[2], 16)
                if a not in seen:
                    seen.add(a)
                    if shadow.get(a) != (v & 255) or shadow.get(a + 1) != (v >> 8):
                        changed = True
                        poke(a, v & 255)
                        poke(a + 1, v >> 8)
        if changed:
            cmd(2, 0, 0)
            flushes += 1
        for t in g:
            if t[0] == 'P' and t[1] not in ('13', '14'):
                cmd(2, 1, int(t[2], 16), int(t[1]))
            if t[0] in ('W',):
                exp[int(t[1], 16)] = int(t[2], 16)
                shadow[int(t[1], 16)] = int(t[2], 16)
            if t[0] == 'Y':
                a, v = int(t[1], 16), int(t[2], 16)
                exp[a] = v & 255
                exp[a + 1] = v >> 8
                shadow[a] = v & 255
                shadow[a + 1] = v >> 8
        cmd(2, 3, 0)
    expect(exp)
out.close()
print('rounds', ROUNDS, 'model z flushes', flushes)
