#!/bin/bash
# LQuake: the ESP32's memory path (SPI link -> tape_loader -> LQuake.v's bridge -> lq_bus) and the
# frame fetch, in Questa: ./run_xlink.sh -> PASS / FAIL. One Questa session at a time.
cd "$(dirname "$0")"
Q=/mnt/c/Altera/questa_fse/win64
R=${R:-../../rtl}
L=../../../..
W=work_x
rm -rf $W
mkdir -p $W
$Q/vlib.exe $W/lib >/dev/null
# the bridge: LQuake.v's lines from "Memory commands" up to the computer, unchanged
sed -n '/^\/\* Memory commands/,/^\/\* ---- the computer ---- \*\//p' $R/LQuake.v | sed '$d' > $W/bridge.vh
grep -q "x_tgl  <= !x_tgl" $W/bridge.vh || { echo "FAIL: bridge not found in LQuake.v"; exit 1; }
$Q/vlog.exe -quiet -work $W/lib $L/VEXRISCV/VexRiscvLQ.v || exit 1
$Q/vlog.exe -quiet -work $W/lib $L/LMega/10cl025/rtl/md_sdram.v $R/lq_bus.v $L/LDoom/10cl025/rtl/dm_video.v $R/lq_audio.v \
    $R/lq_accel.v $R/lq_span.v $R/lq_blocks.v $R/lq_poly.v $R/lq_zspan.v $R/lq_cache.v $R/lq_soc.v \
    $L/LSpectrum/ep4_ce15/rtl/esp_link.v $L/LSpectrum/ep4_ce15/rtl/tape_loader.v || exit 1
$Q/vlog.exe -quiet -work $W/lib -sv +incdir+$W "$@" $L/LSpectrum/ep4_ce15/sim/sdram_model.sv tb_xlink.sv || exit 1
for try in $(seq 1 400); do
    $Q/vsim.exe -c -quiet -lib $W/lib -t ps -suppress 7061,8315 tb_xlink -do "run -all; quit -f" | grep -vE '^# (//|Loading|\s*$)' | tr -d '\r' > $W/run.log
    grep -q "License checkout has been disallowed" $W/run.log || break
    sleep $((20 + RANDOM % 20))
done
tail -n 30 $W/run.log
