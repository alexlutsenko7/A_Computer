#!/bin/bash
# run_sim.sh -- LDuke: the drawing unit (rtl/dk_accel.v) in Questa through LQuake's lq_bus, md_sdram and the
# SDRAM model, against the C model (sim/model) on random vectors (mk_vec.c). One simulation at a time.
#   run_sim.sh [PHASES] [COMMANDS] [SEED]
set -e
cd "$(dirname "$0")"
Q=${QUESTA:-/mnt/c/Altera/questa_fse/win64}
R=../../rtl
mkdir -p work
/mnt/c/Tools/w64devkit/w64devkit/bin/gcc.exe -O2 -Wall -o work/mk_vec.exe mk_vec.c ../model/dk_accel_model.c
(cd work && ./mk_vec.exe ${1:-8} ${2:-60} ${3:-1})
cd work && rm -rf qwork && $Q/vlib.exe qwork > /dev/null
$Q/vlog.exe -quiet -work qwork -sv ../../../../../LSpectrum/ep4_ce15/sim/sdram_model.sv ../../../../../LMega/10cl025/rtl/md_sdram.v \
    ../../../../../LQuake/10cl025/rtl/lq_bus.v ../../../../../LQuake/10cl025/rtl/lq_cache.v ../$R/dk_accel.v ../tb_dk_accel.sv
$Q/vsim.exe -c -quiet -lib qwork tb_dk_accel -do "run -all; quit -f" | tr -d "\r" | grep -E "^# (phase|commands|started|PASS|FAIL)|STUCK|ERROR|Error|Fatal" | head -60
