#!/bin/bash
# run_sim.sh -- LAmiga whole-machine simulation (Questa): tb_amiga.sv (link frames -> SPI tunnel -> the Minimig
# core; a 68000 test program blinks the power LED). One Questa session at a time. Extra arguments go to vlog (tb).
cd "$(dirname "$0")"
Q=${QUESTA:-/mnt/c/Altera/questa_fse/win64}
QL=/mnt/c/Altera/quartus/eda/sim_lib
R=../rtl
M=../../../MINIMIG/rtl
L=../../..
mkdir -p work && cd work
rm -rf qwork
mkdir -p simcopy
$Q/vlib.exe qwork >/dev/null
$Q/vlog.exe -quiet -timescale 1ns/1ps -work qwork $(wslpath -w $QL/altera_mf.v) || exit 1
# the CPU with start values for its signals (vhdl_init.py: the FPGA's flip-flops start at 0, Questa's at 'U')
python3 -I ../vhdl_init.py simcopy ../$M/tg68k/TG68K_Pack.vhd ../$M/tg68k/TG68K_ALU.vhd ../$M/tg68k/TG68KdotC_Kernel.vhd ../$M/soc/TG68K.vhd || exit 1
# TG68K.vhd instantiates the kernel without a component declaration (Quartus takes it, Questa leaves it unbound)
sed -i 's/pf68K_Kernel_inst: *work.TG68KdotC_Kernel/pf68K_Kernel_inst: entity work.TG68KdotC_Kernel/' simcopy/TG68K.vhd
$Q/vcom.exe -quiet -2008 -work qwork simcopy/TG68K_Pack.vhd simcopy/TG68K_ALU.vhd simcopy/TG68KdotC_Kernel.vhd simcopy/TG68K.vhd || exit 1
# Questa wants a declaration before its first use, Quartus does not: two core files are copied for the simulation
# with those declarations moved up (the files in MINIMIG/ stay unchanged)
mkdir -p simcopy
sed -e 's#^assign rdram = bplcon2\[8\] \& aga;#wire loct; wire [24-1:0] clut_rgb;\n&#' -e 's#^wire          loct; #// loct #' \
    -e 's#^wire  \[24-1:0\] clut_rgb; #// clut_rgb #' ../$M/minimig/denise.v > simcopy/denise.v
sed -e '0,/^reg  \[4-1:0\] potcap;/s##reg  [4-1:0] potcap; reg [8-1:0] cd32pad1_reg; reg [8-1:0] cd32pad2_reg;#' \
    -e 's#^reg \[8-1:0\] cd32pad\([12]\)_reg;#// cd32pad\1_reg#' ../$M/minimig/userio.v > simcopy/userio.v
$Q/vlog.exe -quiet -timescale 1ns/1ps -sv -work qwork +define+SOC_SIM +incdir+../$M/minimig simcopy/denise.v simcopy/userio.v \
    $(ls ../$M/minimig/*.v | grep -v -e akiko.v -e debug.v -e /denise.v -e /userio.v) ../$M/clock/amiga_clk.v || exit 1
# the CPU cache with its block RAMs as Quartus builds them (SOC_SIM would want other memory files)
$Q/vlog.exe -quiet -timescale 1ns/1ps -work qwork ../$M/io/i_sync.v \
    ../$M/fifo/sync_fifo.v ../$M/sdram/sdram_ctrl.v ../$M/sdram/tpram_be_512x16.v ../$M/sdram/tpram_128x32.v \
    ../$M/sdram/dpram_256x32.v ../$M/sdram/dpram_be_1024x16.v ../$M/sdram/cpu_cache_new.v || exit 1
$Q/vlog.exe -quiet -timescale 1ns/1ps -work qwork +define+CYCLONE10LP ../$R/LAmiga.v ../$R/am_keyboard.v ../$R/am_video.v ../$R/am_spi.v \
    ../$L/LSpectrum/ep4_ce15/rtl/tape_loader.v ../$L/LSpectrum/ep4_ce15/rtl/esp_link.v ../$L/LSpectrum/ep4_ce15/rtl/sd_dac.v \
    ../$L/LSpectrum/ep4_ce15/rtl/bt_i2s.v ../$L/LNES/ep4_ce15/rtl/md_pads.v ../$L/LSpectrum/ep4_ce15/rtl/osd_joy.v || exit 1
$Q/vlog.exe -quiet -timescale 1ns/1ps -work qwork -sv "$@" ../am_sdram_model.sv ../tb_amiga.sv || exit 1
mkdir -p rtl ../../../AMenu/ep4_ce15/rtl 2>/dev/null
cp ../$R/am_keymap.hex rtl/
$Q/vsim.exe -c -quiet -t ps -voptargs="+initreg+0 +initmem+0" -lib qwork -suppress 7061,8315,3015,3017,3722,3009 tb_amiga -do "set NumericStdNoWarnings 1; set StdArithNoWarnings 1; run -all; quit -f" | grep -vE '^# (//|Loading|\s*$)' | tr -d '\r' > run.log
tail -n 40 run.log
