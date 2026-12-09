#!/bin/bash
# LDoom: the ESP32's memory path (SPI link -> tape_loader -> LDoom.v's bridge -> dm_bus) and the
# frame fetch, in Questa: ./run_xlink.sh -> PASS / FAIL. One Questa session at a time.
cd "$(dirname "$0")"
Q=/mnt/c/Altera/questa_fse/win64
R=${R:-../../rtl}
L=../../../..
W=work_x
rm -rf $W
mkdir -p $W
$Q/vlib.exe $W/lib >/dev/null
# the bridge: LDoom.v's lines from "Memory commands" up to the computer, unchanged
sed -n '/^\/\* Memory commands/,/^\/\* ---- the computer ---- \*\//p' $R/LDoom.v | sed '$d' > $W/bridge.vh
grep -q "x_tgl  <= !x_tgl" $W/bridge.vh || { echo "FAIL: bridge not found in LDoom.v"; exit 1; }
JTOPL=$(sed -n 's/^ *- \(jtopl.*\.v\)$/\1/p' $L/JTOPL/common.yaml $L/JTOPL/jt26.yaml $L/JTOPL/jtopl2.yaml | sed "s|^|$L/JTOPL/hdl/|" | tr '\n' ' ')
$Q/vlog.exe -quiet -work $W/lib $L/VEXRISCV/VexRiscv.v $JTOPL || exit 1
$Q/vlog.exe -quiet -work $W/lib $L/LMega/10cl025/rtl/md_sdram.v $R/dm_bus.v $R/dm_video.v $R/dm_audio.v $R/dm_soc.v \
    $L/LSpectrum/ep4_ce15/rtl/esp_link.v $L/LSpectrum/ep4_ce15/rtl/tape_loader.v || exit 1
$Q/vlog.exe -quiet -work $W/lib -sv +incdir+$W "$@" $L/LSpectrum/ep4_ce15/sim/sdram_model.sv tb_xlink.sv || exit 1
for try in $(seq 1 400); do
    $Q/vsim.exe -c -quiet -lib $W/lib -t ps -suppress 7061,8315 tb_xlink -do "run -all; quit -f" | grep -vE '^# (//|Loading|\s*$)' | tr -d '\r' > $W/run.log
    grep -q "License checkout has been disallowed" $W/run.log || break
    sleep $((20 + RANDOM % 20))
done
tail -n 30 $W/run.log
