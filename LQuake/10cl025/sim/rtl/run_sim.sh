#!/bin/bash
# run_sim.sh -- LQuake's drawing units in Questa against Quake II's own drawing (one simulation at a time)
#   run_sim.sh vectors CARD     the test vectors from the instruction set simulator: the timedemo with
#                               sw/build/lquake_td.bin; spans, surface blocks, model spans and z spans of the
#                               real game (from frame 200 on) into work/*.txt
#   run_sim.sh span|blocks|poly|zspan   one unit against its vectors (every pixel / z value compared)
#   run_sim.sh accel [ROUNDS]   all four units through lq_accel, lq_bus, md_sdram and the SDRAM model, the
#                               vectors mixed in phases (mkmix.py), each phase's memory checked
set -e
cd "$(dirname "$0")"
Q=${QUESTA:-/mnt/c/Altera/questa_fse/win64}
R=../../rtl
mkdir -p work
w() { wslpath -w "$1"; }
case $1 in
vectors)
    [ -f "$2/baseq2/pak0.pak" ] || { echo "no $2/baseq2/pak0.pak"; exit 1; }
    printf '120000 stats\n' > work/vec.script
    (cd ../iss && /mnt/c/Tools/w64devkit/w64devkit/bin/gcc.exe -O2 -o iss_q2.exe iss_q2.c && cmd.exe /c "set ISS_SPANLOG=$(w ../rtl/work)\spans.txt&& set ISS_BLOCKLOG=$(w ../rtl/work)\blocks.txt&& set ISS_POLYLOG=$(w ../rtl/work)\poly.txt&& set ISS_ZLOG=$(w ../rtl/work)\zspan.txt&& set ISS_PROG=$(w ../../sw/build/lquake_td.bin)&& set ISS_MHZ=66&& set ISS_CACHE_KB=8&& iss_q2.exe $(w ../../rtl/lq_boot.hex) x x $(w $2) $(w ../rtl/work/vec.script) $(w ../rtl/work) 120" | tr -d '\r' | grep -a fps)
    wc -l work/*.txt ;;
span|blocks|poly|zspan)
    cd work && rm -rf qwork && $Q/vlib.exe qwork > /dev/null
    for t in spans:span blocks:blocks poly:poly zspan:zspan; do [ ${t#*:} = $1 ] && f=${t%%:*}; done
    $Q/vlog.exe -quiet -work qwork -sv ../$R/lq_$1.v ../$R/lq_cache.v ../tb_$1.sv
    $Q/vsim.exe -c -quiet -lib qwork tb_$1 -do "run -all; quit -f" | tr -d '\r' | grep -E "^# (pixels|commands|spans|busy)|Error|Fatal" ;;
accel)
    python3 mkmix.py ${2:-3}
    mv -f mix.txt work/ && cd work && rm -rf qwork && $Q/vlib.exe qwork > /dev/null
    $Q/vlog.exe -quiet -work qwork -sv ../../../../../LSpectrum/ep4_ce15/sim/sdram_model.sv ../../../../../LMega/10cl025/rtl/md_sdram.v \
        ../$R/lq_accel.v ../$R/lq_bus.v ../$R/lq_span.v ../$R/lq_blocks.v ../$R/lq_poly.v ../$R/lq_zspan.v ../$R/lq_cache.v ../tb_accel.sv
    $Q/vsim.exe -c -quiet -lib qwork tb_accel -do "run -all; quit -f" | tr -d "\r" | grep -E "^# (phase|commands|busy)|STUCK|ERROR|Error|Fatal" | head -40 ;;
*) echo "run_sim.sh vectors CARD | span | blocks | poly | zspan | accel [ROUNDS]" ;;
esac
