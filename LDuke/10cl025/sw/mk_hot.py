#!/usr/bin/env python3
# mk_hot.py -- LDuke (LQuake's tool; its profile file dk_hot.prof, the simulator's 4 MB profile): where the hot
# functions go in the program, so they collide least in the instruction cache
#
# The CPU's instruction cache is 8 KB, direct-mapped, 32-byte lines: code 8 KB apart (or a multiple) uses the
# same cache lines, and two such functions that run in turn push each other out. This tool colours the cache.
#
# Step 1, once from a simulator run (sim/iss: ISS_PROF_FROM, ISS_PCTRACE) of a program built with
# -ffunction-sections:
#   python3 mk_hot.py profile PROF.BIN PCTRACE.BIN SYMS.TXT
#   PROF.BIN    cycles per instruction word (heat of each function)
#   PCTRACE.BIN every 256th instruction's address (which functions run close together in time)
#   SYMS.TXT    "riscv-none-elf-nm -n -S --defined-only" of that program
# writes port/dk_hot.prof (kept with the sources): the hot functions with their heat, the pairs with their
# affinity (samples of one window of WINDOW samples count as "together").
#
# Step 2, in build.sh for every program, before it is linked:
#   python3 mk_hot.py place SECS.TXT OUT.LD
#   SECS.TXT    "riscv-none-elf-objdump -h" of the program's object files (the sections' real sizes)
# writes OUT.LD (included by port/link.ld) and OUT.LD.plan: the hot functions, hottest first, each at the
# 32-byte aligned start where its cache lines collide least with the functions already placed (weighted by
# affinity), in the 8 KB pages of the hot area; the gaps filled with cold functions (largest first).
#
# Step 3, after linking:
#   python3 mk_hot.py check SYMS.TXT OUT.LD.plan        the linked addresses against the plan (exit 1 if not)
import bisect
import collections
import struct
import sys

# the profile: one 64-bit counter per instruction word of the first 4 MB (sim/iss: profsave)
PROF_WORDS = 0x100000
WORD_BYTES = 4
# the cache: lines, line size, page (= cache size)
LINE = 32
SETS = 256
PAGE = LINE * SETS
# the hot area's start (behind the start code) and the share of the cycles that counts as hot
HOT_BASE = 0x1000
HOT_SHARE = 0.985
# the hot area: at most this many pages more than its code needs; a new page must cut the cost this many times
EXTRA_PAGES = 3
NEW_PAGE_GAIN = 4
# the trace window (samples of 256 instructions): functions in one window run "together"
WINDOW = 16
# the profile's summary
PROF_OUT = 'port/dk_hot.prof'


def read_syms(path):
    """the functions, sorted by address: (address, size, name)"""
    syms = []
    for line in open(path):
        f = line.split()
        if len(f) >= 4 and f[2] in 'tTwW':
            syms.append((int(f[0], 16), int(f[1], 16), f[3]))
    syms.sort()
    return syms


def owner_index(syms):
    """a lookup: address -> function name (or None)"""
    starts = [s[0] for s in syms]

    def owner(addr):
        k = bisect.bisect_right(starts, addr) - 1
        if k >= 0 and addr < syms[k][0] + max(syms[k][1], WORD_BYTES):
            return syms[k][2]
        return None
    return owner


def profile(prof_path, trace_path, syms_path):
    """step 1: heat and affinity into PROF_OUT"""
    owner = owner_index(read_syms(syms_path))
    # heat
    prof = struct.unpack('<%dQ' % PROF_WORDS, open(prof_path, 'rb').read())
    heat = collections.Counter()
    for index, c in enumerate(prof):
        if c:
            n = owner(index * WORD_BYTES)
            if n is not None:
                heat[n] += c
    total = sum(heat.values())
    # the hot functions: the hottest that make HOT_SHARE of the cycles
    hot = []
    acc = 0
    for n, c in heat.most_common():
        if acc >= HOT_SHARE * total:
            break
        acc += c
        if n != '_start':
            hot.append(n)
    hot_set = set(hot)
    # affinity from the trace
    raw = open(trace_path, 'rb').read()
    pcs = struct.unpack('<%dI' % (len(raw) // 4), raw)
    names_of = [owner(pc) for pc in pcs]
    aff = collections.Counter()
    for w in range(0, len(pcs) - WINDOW + 1, WINDOW // 2):
        names = sorted(set(n for n in names_of[w:w + WINDOW] if n in hot_set))
        for i in range(len(names)):
            for j in range(i + 1, len(names)):
                aff[(names[i], names[j])] += 1
    with open(PROF_OUT, 'w', newline='\n') as f:
        f.write('# dk_hot.prof -- made by mk_hot.py profile: H function heat (cycles), A function function affinity\n')
        for n in hot:
            f.write('H %s %d\n' % (n, heat[n]))
        for (a, b), c in sorted(aff.items()):
            f.write('A %s %s %d\n' % (a, b, c))
    print('%s: %d hot functions (%.1f %% of the cycles), %d pairs' % (PROF_OUT, len(hot), 100.0 * acc / total,
                                                                    len(aff)))


def read_secs(path):
    """the object files' function sections (objdump -h): name -> size (4-byte rounded); names in more than one
    object file are left out"""
    count = collections.Counter()
    size = {}
    for line in open(path):
        f = line.split()
        if len(f) >= 3 and f[1].startswith('.text.'):
            name = f[1][len('.text.'):]
            count[name] += 1
            size[name] = (int(f[2], 16) + 3) & ~3
    return {n: z for n, z in size.items() if count[n] == 1}


def lines_of(addr, size):
    """the cache sets a function at addr uses"""
    return [l % SETS for l in range(addr // LINE, (addr + size - 1) // LINE + 1)]


def free(pages, addr, nlines):
    """the lines from addr on are free (pages beyond the last count as free)"""
    for k in range(nlines):
        a = addr + k * LINE - HOT_BASE
        p, s = a // PAGE, (a % PAGE) // LINE
        if p < len(pages) and pages[p][s] is not None:
            return False
    return True


def take(pages, addr, nlines, name):
    """the lines from addr on belong to name (pages added as needed)"""
    for k in range(nlines):
        a = addr + k * LINE - HOT_BASE
        p, s = a // PAGE, (a % PAGE) // LINE
        while p >= len(pages):
            pages.append([None] * SETS)
        pages[p][s] = name


def place(secs_path, out_path):
    """step 2: the placement of this program's functions"""
    size = read_secs(secs_path)
    hot = []
    partners = collections.defaultdict(dict)
    for line in open(PROF_OUT):
        f = line.split()
        if f[0] == 'H' and size.get(f[1], 0) > 0:
            hot.append(f[1])
        elif f[0] == 'A':
            partners[f[1]][f[2]] = int(f[3])
            partners[f[2]][f[1]] = int(f[3])
    hot_set = set(hot)
    pages = []
    where = {}
    max_pages = (sum(size[n] for n in hot) + PAGE - 1) // PAGE + EXTRA_PAGES
    # the cache set of the hot area's first line
    base_set = (HOT_BASE // LINE) % SETS
    for n in hot:
        nlines = (size[n] + LINE - 1) // LINE
        # the weight of each cache set: the affinity of the functions already in it
        weight = [0] * SETS
        for b, c in partners[n].items():
            if b in where:
                for s in lines_of(where[b], size[b]):
                    weight[s] += c
        # every start line, cheapest first
        cost = sorted((sum(weight[(base_set + l + k) % SETS] for k in range(nlines)), l) for l in range(SETS))
        # the cheapest start that fits a page already there
        best = None
        for c, l in cost:
            for p in range(len(pages)):
                addr = HOT_BASE + p * PAGE + l * LINE
                if free(pages, addr, nlines):
                    best = (c, addr)
                    break
            if best is not None:
                break
        # a new page only when none fits, or when it is much cheaper and the area stays small
        if (best is None) or ((cost[0][0] * NEW_PAGE_GAIN < best[0]) and (len(pages) < max_pages)):
            best = (cost[0][0], HOT_BASE + len(pages) * PAGE + cost[0][1] * LINE)
        take(pages, best[1], nlines, n)
        where[n] = best[1]
    # the cold functions fill the gaps (largest first, 4-byte aligned behind each other)
    end = HOT_BASE + len(pages) * PAGE
    items = sorted((a, n) for n, a in where.items())
    cold = sorted((n for n in size if n not in hot_set), key=lambda n: -size[n])
    gaps = []
    cur = HOT_BASE
    for a, n in items:
        if a > cur:
            gaps.append([cur, a])
        cur = max(cur, a + size[n])
    filled = []
    for n in cold:
        for g in gaps:
            start = (g[0] + 3) & ~3
            if start + size[n] <= g[1]:
                filled.append((start, n))
                g[0] = start + size[n]
                break
    out = sorted(items + filled)
    with open(out_path, 'w', newline='\n') as f:
        f.write('/* made by mk_hot.py place: the hot functions where they collide least in the instruction cache, */\n')
        f.write('/* the gaps filled with cold ones */\n')
        for a, n in out:
            f.write('        . = 0x%06X;\n        *(.text.%s)\n' % (a, n))
        f.write('        . = 0x%06X;\n' % end)
    with open(out_path + '.plan', 'w', newline='\n') as f:
        for a, n in out:
            f.write('%08x %s\n' % (a, n))
    print('%s: %d hot functions (%d bytes) in %d pages, %d cold ones in the gaps' %
          (out_path, len(hot), sum(size[n] for n in hot), len(pages), len(filled)))


def check(syms_path, plan_path):
    """step 3: the linked program against the plan; the number of differences"""
    addr = {s[2]: s[0] for s in read_syms(syms_path)}
    bad = 0
    dropped = 0
    for line in open(plan_path):
        a, n = line.split()
        if n not in addr:
            # an unused function the linker left out (--gc-sections): its place stays empty
            dropped += 1
        elif addr[n] != int(a, 16):
            bad += 1
            if bad <= 10:
                print('%s: planned %s, linked %08x' % (n, a, addr[n]))
    print('placement check: %d differences (%d unused functions left out)' % (bad, dropped))
    return bad


if __name__ == '__main__':
    if len(sys.argv) == 5 and sys.argv[1] == 'profile':
        profile(sys.argv[2], sys.argv[3], sys.argv[4])
    elif len(sys.argv) == 4 and sys.argv[1] == 'place':
        place(sys.argv[2], sys.argv[3])
    elif len(sys.argv) == 4 and sys.argv[1] == 'check':
        sys.exit(1 if check(sys.argv[2], sys.argv[3]) else 0)
    else:
        sys.exit('use: mk_hot.py profile PROF.BIN PCTRACE.BIN SYMS.TXT | place SECS.TXT OUT.LD | check SYMS.TXT PLAN')
