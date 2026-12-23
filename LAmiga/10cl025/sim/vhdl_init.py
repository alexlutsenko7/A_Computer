#!/usr/bin/env python3
# vhdl_init.py -- LAmiga simulation: copies of VHDL files in which every signal declared without a start value
# gets one (0), as the FPGA's flip-flops start at 0 (Questa starts them at 'U'). Used by run_sim.sh for the TG68K
# CPU; the files in MINIMIG/ stay unchanged.  vhdl_init.py OUTDIR FILE...
import os
import re
import sys

# a signal declaration without a start value: "signal names : type;" (one line)
DECL = re.compile(r'^(\s*signal\s+[^:]+:\s*)([^;:=]+?)(\s*;)(.*)$', re.IGNORECASE)


def init_for(type_text):
    """the start value for a type, or None"""
    t = type_text.strip().lower()
    if t.startswith('std_logic_vector') or t.startswith('unsigned') or t.startswith('signed') or t.startswith('bit_vector'):
        return "(others => '0')"
    if t in ('std_logic', 'bit', 'std_ulogic'):
        return "'0'"
    if t in ('boolean',):
        return 'false'
    if t.startswith('integer') or t.startswith('natural'):
        return '0'
    return None


def main():
    """copy each file with start values added"""
    out_dir = sys.argv[1]
    os.makedirs(out_dir, exist_ok=True)
    for path in sys.argv[2:]:
        lines = open(path, encoding='latin1').read().split('\n')
        for i, line in enumerate(lines):
            m = DECL.match(line)
            if m:
                value = init_for(m.group(2))
                if value is not None:
                    lines[i] = m.group(1) + m.group(2) + ' := ' + value + m.group(3) + m.group(4)
        open(os.path.join(out_dir, os.path.basename(path)), 'w', encoding='latin1').write('\n'.join(lines))


if __name__ == '__main__':
    main()
