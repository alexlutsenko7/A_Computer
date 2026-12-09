#!/bin/bash
# run.sh -- LQuake in the instruction set simulator (Windows gcc from w64devkit; run from WSL)
#   run.sh speed CARD [MHZ]        the timedemo (q2demo1.dm2) as fast as it goes: frames per second
#   run.sh game  CARD SCRIPT [S]   the game as the user starts it, keys from SCRIPT (game.script: menus, a new
#                                  game, walking, firing; save.script: save and load through the console);
#                                  shots and the sound into out_game/
# CARD = a folder like the SD card's QUAKE2: baseq2/pak0.pak (the demo's, or the full game's) and the folders
# baseq2/save/current, save0 .. save14 (the script makes them). Build the programs first (sw/build.sh).
set -e
cd "$(dirname "$0")"
GCC=${W64GCC:-/mnt/c/Tools/w64devkit/w64devkit/bin/gcc.exe}
"$GCC" -O2 -o iss_q2.exe iss_q2.c
mode=$1; card=$2
[ -f "$card/baseq2/pak0.pak" ] || { echo "no $card/baseq2/pak0.pak"; exit 1; }
mkdir -p "$card/baseq2/save/current"; for i in $(seq 0 14); do mkdir -p "$card/baseq2/save/save$i"; done
w() { wslpath -w "$1" 2>/dev/null || echo "$1"; }
if [ "$mode" = speed ]; then
    printf '200000 stats\n' > speed.script
    mkdir -p out_speed
    cmd.exe /c "set ISS_PROG=$(w ../../sw/build/lquake_td.bin)&& set ISS_MHZ=${3:-66}&& set ISS_CACHE_KB=8&& iss_q2.exe $(w ../../rtl/lq_boot.hex) x x $(w $card) speed.script out_speed 200" 2>&1 | tr -d '\r' | grep -aE "fps"
else
    mkdir -p out_game
    cmd.exe /c "${ISS_EXTRA}set ISS_PROG=$(w ../../sw/build/lquake.bin)&& set ISS_MHZ=66&& set ISS_CACHE_KB=8&& iss_q2.exe $(w ../../rtl/lq_boot.hex) x x $(w $card) $3 out_game ${4:-110}" 2>&1 | tr -d '\r' | grep -aE "shot|Saving|Loading|Map:|rror" | cut -c1-100
fi
