#!/bin/bash
# LDoom RTL simulation (Questa, Windows install, from WSL): ./run_sim.sh [vlog defines...]
#   default: the boot ROM loads the self-test (sw/test) from the flash model -> PASS / FAIL
#   +define+DOOM +define+RUN_MS=n: Doom (sw/build/ldoom.bin) and WAD=<file> straight in the SDRAM model
# Run sw/build.sh first. One Questa session at a time (the free licence).
cd "$(dirname "$0")"
Q=/mnt/c/Altera/questa_fse/win64
R=../../rtl
L=../../../..
LEN=$(python3 -I ../../tools/hex2mem.py ../../sw/build/test_rom.hex test_rom.mem) || exit 1
if [[ " $* " == *DOOM* ]]; then
    cp ../../sw/build/ldoom.bin ldoom.bin
    cp "${WAD:-$L/tmp/ldoom_wad/DOOM1.WAD}" wad.bin || exit 1
fi
rm -rf work
$Q/vlib.exe work >/dev/null
# the OPL2's files: JTOPL's lists (jtopl2.yaml -> jt26.yaml -> common.yaml)
JTOPL=$(sed -n 's/^ *- \(jtopl.*\.v\)$/\1/p' $L/JTOPL/common.yaml $L/JTOPL/jt26.yaml $L/JTOPL/jtopl2.yaml | sed "s|^|$L/JTOPL/hdl/|" | tr '\n' ' ')
$Q/vlog.exe -quiet $L/VEXRISCV/VexRiscv.v $JTOPL || exit 1
$Q/vlog.exe -quiet $L/LMega/10cl025/rtl/md_sdram.v $R/dm_bus.v $R/dm_video.v $R/dm_audio.v $R/dm_soc.v || exit 1
$Q/vlog.exe -quiet -sv +define+IMG_LEN=$LEN "$@" $L/LSpectrum/ep4_ce15/sim/sdram_model.sv $L/LSpectrum/ep4_ce15/sim/flash_model.v tb_ldoom.sv || exit 1
for try in $(seq 1 400); do
    $Q/vsim.exe -c -quiet -t ps -suppress 7061,8315 tb_ldoom -do "run -all; quit -f" | grep -vE '^# (//|Loading|\s*$)' | tr -d '\r' > run.log
    grep -q "License checkout has been disallowed" run.log || break
    sleep $((20 + RANDOM % 20))
done
[ -f frame.ppm ] && python3 -c "
from PIL import Image
im = Image.open('frame.ppm'); im.point(lambda v: v * 17).save('frame.png')" 2>/dev/null
tail -n 30 run.log
