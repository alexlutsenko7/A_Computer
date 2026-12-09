#!/bin/bash
# run_machine.sh -- LQuake RTL simulation of the whole computer (lq_soc, Questa): the boot ROM loads the self-test
# (sw/test) from the flash model -> PASS / FAIL. Run sw/build.sh first. One Questa session at a time.
cd "$(dirname "$0")"
Q=${QUESTA:-/mnt/c/Altera/questa_fse/win64}
R=../../rtl
L=../../../..
mkdir -p work && cd work
LEN=$(python3 -I $L/../LDoom/10cl025/tools/hex2mem.py ../../../sw/build/test_rom.hex test_rom.mem) || exit 1
rm -rf qwork
$Q/vlib.exe qwork >/dev/null
$Q/vlog.exe -quiet -work qwork $L/../VEXRISCV/VexRiscvLQ.v || exit 1
$Q/vlog.exe -quiet -work qwork $L/../LMega/10cl025/rtl/md_sdram.v ../$R/lq_bus.v $L/../LDoom/10cl025/rtl/dm_video.v ../$R/lq_audio.v \
    ../$R/lq_accel.v ../$R/lq_span.v ../$R/lq_blocks.v ../$R/lq_poly.v ../$R/lq_zspan.v ../$R/lq_cache.v ../$R/lq_soc.v || exit 1
$Q/vlog.exe -quiet -work qwork -sv +define+IMG_LEN=$LEN "$@" $L/../LSpectrum/ep4_ce15/sim/sdram_model.sv $L/../LSpectrum/ep4_ce15/sim/flash_model.v ../tb_lquake.sv || exit 1
cp ../$R/lq_boot.hex .
$Q/vsim.exe -c -quiet -t ps -lib qwork -suppress 7061,8315 tb_lquake -do "run -all; quit -f" | grep -vE '^# (//|Loading|\s*$)' | tr -d '\r' > run.log
tail -n 20 run.log
