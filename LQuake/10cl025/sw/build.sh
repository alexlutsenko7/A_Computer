#!/bin/bash
# build.sh -- LQuake's software: the boot ROM (rtl/lq_boot.hex), the Quake II program (../lquake_rom.hex for the
# flash's ROM area, build/lquake.bin for the simulator) and the timedemo program (build/lquake_td.bin, the
# simulator's speed test). Run in LQuake/10cl025/sw.
# The RISC-V compiler is the Windows build of xPack's riscv-none-elf-gcc; from WSL it runs through cmd.exe.
set -e
cd "$(dirname "$0")"
TC='C:\Tools\xpack-riscv-none-elf-gcc\bin\riscv-none-elf'
rv() { cmd.exe /c "$TC-$*" 2>&1 | tr -d '\r'; return ${PIPESTATUS[0]}; }
ARCH="-march=rv32imf_zicsr -mabi=ilp32f"
Q=../../../QUAKE2
LD=../../../LDoom/10cl025
mkdir -p build
# boot ROM: 1 KB block RAM (RV32IM code only)
rv gcc -march=rv32im -mabi=ilp32 -Wa,-march=rv32im_zicsr -Os -ffreestanding -nostdlib -Wall -Wextra -Icommon -T boot/boot.ld boot/start.S boot/boot.c -o build/boot.elf
rv objcopy -O binary build/boot.elf build/boot.bin
python3 $LD/tools/mk_boothex.py build/boot.bin ../rtl/lq_boot.hex
# id's sources: the engine's folders, minus the system-specific files and the ones patched/ replaces
SRC=""
for f in $Q/client/*.c; do case $f in *x86.c|*snd_mix.c) ;; *) SRC="$SRC $f";; esac; done
for f in cmd cmodel common crc cvar files md4 net_chan pmove; do SRC="$SRC $Q/qcommon/$f.c"; done
SRC="$SRC $(ls $Q/server/*.c | grep -v sv_null | tr '\n' ' ')"
SRC="$SRC $(ls $Q/game/*.c | grep -v -e q_shared.c -e g_items.c | tr '\n' ' ')"
SRC="$SRC $(ls $Q/ref_soft/*.c | grep -v -e r_scan.c -e r_surf.c -e r_main.c -e r_polyse.c -e r_alias.c | tr '\n' ' ')"
SRC="$SRC patched/r_scan.c patched/r_surf.c patched/r_main.c patched/r_polyse.c patched/q_shared.c patched/g_items.c patched/snd_mix.c patched/r_alias.c"
SRC="$SRC $Q/null/cd_null.c $Q/null/in_null.c $Q/null/vid_null.c"
echo $SRC | tr ' ' '\n' | sed 's|^|"|; s|$|"|' > build/src.rsp
PORT="port/q2_accel.c port/q2_sys.c port/q2_vid.c port/q2_files.c port/q2_input.c port/lq_trap.c port/lq_con.c port/lq_time.c port/lq_load.c port/lq_sv.c port/lq_mem.c port/lq_cheat.c"
# one program: $1 = its name, the rest = its defines
program() {
    local out=$1; shift
    rm -f build/*.o
    rv gcc $ARCH ${QOPT:--O2} -ffunction-sections -std=gnu99 -fcommon -fno-strict-aliasing -fsingle-precision-constant -w -fpermissive -include ctype.h -include port/q2fix.h -I$Q/game -I$Q/ref_soft -Iport -Icommon -DGAME_HARD_LINKED -DREF_HARD_LINKED "$@" -c @build/src.rsp
    rv gcc $ARCH ${QOPT:--O2} -ffunction-sections -std=gnu99 -fno-strict-aliasing -fsingle-precision-constant -w -I$Q -Iport -Icommon -include port/q2fix.h -DGAME_HARD_LINKED -DREF_HARD_LINKED "$@" -c $PORT $( [ "$out" = lquake ] && echo port/q2_snd.c || echo $Q/null/snddma_null.c )
    rv gcc $ARCH -Wa,-march=rv32imf_zicsr -Iport -Icommon -c port/start.S
    mv -f *.o build/
    # the hot functions where they collide least in the instruction cache (mk_hot.py, port/q2_hot.prof)
    rv objdump -h $(ls build/*.o | tr '\n' ' ') > build/$out.secs
    python3 mk_hot.py place build/$out.secs build/q2_hot.ld
    rv gcc $ARCH -nostartfiles -specs=nano.specs -u _printf_float -u _scanf_float -T port/q2.ld -Wl,--gc-sections -Wl,-Map=build/$out.map $(ls build/*.o | tr '\n' ' ') -lm -o build/$out.elf
    rv nm -n -S --defined-only build/$out.elf > build/$out.syms
    python3 mk_hot.py check build/$out.syms build/q2_hot.ld.plan
    rv size build/$out.elf
    rv objcopy -O binary build/$out.elf build/$out.bin
}
# the game (sound on), and the speed test (the timedemo, no sound)
program lquake -DL_HW -DL_SND $LQ_DEFS
python3 $LD/tools/mk_romhex.py build/lquake.bin ../lquake_rom.hex
program lquake_td -DL_HW -DL_TIMEDEMO
# the RTL self-test (sim/rtl/tb_lquake.sv): an image like the program's
# (no hot-function placement: the self-test has none of the game's functions)
echo "/* empty: the self-test */" > build/q2_hot.ld
rv gcc -march=rv32im -mabi=ilp32 -Wa,-march=rv32im_zicsr -O2 -ffreestanding -nostdlib -Wall -Wextra -Icommon -T port/q2.ld test/start.S test/test.c -o build/test.elf
rv objcopy -O binary build/test.elf build/test.bin
python3 $LD/tools/mk_romhex.py build/test.bin build/test_rom.hex
