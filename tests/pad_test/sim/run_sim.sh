#!/bin/bash
# run_sim.sh -- md_pads.v + osd_joy.v against pad models (Questa FSE); run in this folder
Q=/mnt/c/Altera/questa_fse/win64
cd "$(dirname "$0")"
rm -rf work
$Q/vlib.exe work > /dev/null
$Q/vlog.exe -quiet -sv ../../../LNES/ep4_ce15/rtl/md_pads.v ../../../LSpectrum/ep4_ce15/rtl/osd_joy.v tb_md_pads.sv || exit 1
$Q/vsim.exe -c -quiet tb_md_pads -do "run -all; quit -f" | grep -E "PASS|FAIL|Error|ALL"
