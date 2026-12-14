#!/bin/bash
# run_machine.sh -- LDuke RTL simulation of the whole computer (dk_soc, Questa): the boot ROM loads the self-test
# (sw/test: memory, registers, the drawing unit through its registers) from the flash model -> PASS / FAIL.
# Run sw/build.sh first. One Questa session at a time. (From LQuake's run_machine.sh.)
cd "$(dirname "$0")"
Q=${QUESTA:-/mnt/c/Altera/questa_fse/win64}
R=../../rtl
L=../../../..
mkdir -p work && cd work
LEN=$(python3 -I $L/../LDoom/10cl025/tools/hex2mem.py ../../../sw/build/test_rom.hex test_rom.mem) || exit 1
rm -rf qwork
$Q/vlib.exe qwork >/dev/null
$Q/vlog.exe -quiet -work qwork $L/../VEXRISCV/VexRiscvLQ.v || exit 1
$Q/vlog.exe -quiet -work qwork $L/../JTOPL/hdl/*.v || exit 1
$Q/vlog.exe -quiet -work qwork $L/../LMega/10cl025/rtl/md_sdram.v $L/../LQuake/10cl025/rtl/lq_bus.v $L/../LQuake/10cl025/rtl/lq_cache.v \
    $L/../LDoom/10cl025/rtl/dm_video.v ../$R/dk_audio.v ../$R/dk_accel.v ../$R/dk_soc.v || exit 1
$Q/vlog.exe -quiet -work qwork -sv +define+IMG_LEN=$LEN "$@" $L/../LSpectrum/ep4_ce15/sim/sdram_model.sv $L/../LSpectrum/ep4_ce15/sim/flash_model.v ../tb_lduke.sv || exit 1
cp ../$R/dk_boot.hex .
$Q/vsim.exe -c -quiet -t ps -lib qwork -suppress 7061,8315 tb_lduke -do "run -all; quit -f" | grep -vE '^# (//|Loading|\s*$)' | tr -d '\r' > run.log
tail -n 20 run.log
