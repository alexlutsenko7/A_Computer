#!/bin/bash
# build.sh -- LDuke's software: the boot ROM (rtl/dk_boot.hex) and the Duke Nukem 3D program (lduke_rom.hex for
# the flash's ROM area, lduke.bin for the simulator). Run in LDuke/10cl025/sw.
# The RISC-V compiler is the Windows build of xPack's riscv-none-elf-gcc; from WSL it runs through cmd.exe.
set -e
cd "$(dirname "$0")"
TC='C:\Tools\xpack-riscv-none-elf-gcc\bin\riscv-none-elf'
rv() { cmd.exe /c "$TC-$*" 2>&1 | tr -d '\r'; return ${PIPESTATUS[0]}; }
ARCH="-march=rv32imf_zicsr -mabi=ilp32f"
BOOTARCH="-march=rv32im -mabi=ilp32 -Wa,-march=rv32im_zicsr"
G=../../../DUKE3D
win() { echo "$1" | sed 's|/|\\|g'; }
mkdir -p build
rm -f build/*.o
# boot ROM: 1 KB block RAM
rv gcc $BOOTARCH -Os -ffreestanding -nostdlib -Wall -Wextra -Icommon -T boot/boot.ld boot/start.S boot/boot.c -o build/boot.elf
rv objcopy -O binary build/boot.elf build/boot.bin
python3 ../tools/mk_boothex.py build/boot.bin ../rtl/dk_boot.hex
# Chocolate Duke3D (DUKE3D/, unchanged): its own C dialect, its warnings are not ours. int32_t is int as on
# the PC (newlib makes it long: the same 32 bits, but the game's headers and files mix the two names);
# copies in patched/ (changes marked LDuke): Apogee's music player, the engine's GRP reader, the sound
# mixer (integers, no FPU) and its reverb (left out), the game's main is called by dk_main.c.
DFL="$ARCH -O2 -ffunction-sections -std=gnu89 -fcommon -fno-strict-aliasing -fno-aggressive-loop-optimizations -DPLATFORM_UNIX -DLITTLE_ENDIAN=1234 -DBYTE_ORDER=1234 -U__INT32_TYPE__ -D__INT32_TYPE__=int -U__UINT32_TYPE__ -D__UINT32_TYPE__=unsigned -include stdint.h -w -Icompat -Iport -Icommon -I$(win $G/Engine/src) -I$(win $G/Game/src) -iquote $(win $G/Game/src/audiolib)"
ESRC="cache engine fixedPoint_math tiles dummy_multi network"
GSRC="actors animlib config console control cvar_defs cvars gamedef global keyboard menues player rts scriplib sector sounds"
ASRC="fx_man ll_man multivoc pitch user al_midi gmtimbre nodpmi"
: > build/duke_src.rsp
for f in $ESRC; do echo "\"$(win $G/Engine/src/$f.c)\"" >> build/duke_src.rsp; done
for f in $GSRC; do echo "\"$(win $G/Game/src/$f.c)\"" >> build/duke_src.rsp; done
for f in $ASRC; do echo "\"$(win $G/Game/src/audiolib/$f.c)\"" >> build/duke_src.rsp; done
echo '"patched\midi.c"' >> build/duke_src.rsp
echo '"patched\filesystem.c"' >> build/duke_src.rsp
echo '"patched\mv_mix.c"' >> build/duke_src.rsp
echo '"patched\mvreverb.c"' >> build/duke_src.rsp
echo '"patched\draw.c"' >> build/duke_src.rsp
rv gcc $DFL -c @build/duke_src.rsp
rv gcc $DFL -Dmain=duke_main -c $(win $G/Game/src/game.c)
# premap.c waits for a sound in a loop on a variable that is not volatile (the sound interrupt changes it):
# without optimisation, as Chocolate Duke3D's own build compiles it
rv gcc $DFL -O0 -c $(win $G/Game/src/premap.c)
mv -f *.o build/
# the port (our code: warnings on)
PSRC="port/start.S port/dk_main.c port/dk_files.c port/dk_trap.c port/dk_con.c port/dk_time.c port/dk_display.c port/dk_accel.c port/dk_input.c port/dk_menu.c port/dk_sound.c port/dk_music.c port/dk_opl.c port/dk_task.c port/dk_sdl.c port/dk_compat.c"
PFL="$ARCH -O2 -ffunction-sections -std=gnu99 -fcommon -fno-strict-aliasing -DPLATFORM_UNIX -DLITTLE_ENDIAN=1234 -DBYTE_ORDER=1234 -U__INT32_TYPE__ -D__INT32_TYPE__=int -U__UINT32_TYPE__ -D__UINT32_TYPE__=unsigned -Wall -Wextra -Wno-unused-parameter -Icommon -Icompat -I$(win $G/Engine/src) -I$(win $G/Game/src) -iquote $(win $G/Game/src/audiolib)"
rv gcc $PFL -c $PSRC
mv -f *.o build/
OBJS=$(ls build/*.o | tr '\n' ' ')
# the hot functions where they collide least in the instruction cache (mk_hot.py, port/dk_hot.prof; without a
# profile: no placement)
if [ -f port/dk_hot.prof ]; then
    rv objdump -h $OBJS > build/lduke.secs
    python3 mk_hot.py place build/lduke.secs build/dk_hot.ld
else
    echo "/* no profile (port/dk_hot.prof) yet */" > build/dk_hot.ld
fi
rv gcc $ARCH -nostartfiles -specs=nano.specs -T port/link.ld -Wl,--gc-sections -Wl,--wrap=drawrooms,--wrap=TILE_MakeAvailable,--wrap=setviewback -Wl,-Map=build/lduke.map $OBJS -lm -o build/lduke.elf
rv nm -n -S --defined-only build/lduke.elf > build/lduke.syms
if [ -f port/dk_hot.prof ]; then
    python3 mk_hot.py check build/lduke.syms build/dk_hot.ld.plan
fi
rv size build/lduke.elf
rv objcopy -O binary -R .bss build/lduke.elf build/lduke.bin
python3 ../tools/mk_romhex.py build/lduke.bin ../lduke_rom.hex
# the RTL self-test (sim/rtl): an image like the program's (no hot-function placement)
echo "/* empty: the self-test */" > build/dk_hot.ld
rv gcc $BOOTARCH -O2 -ffreestanding -nostdlib -Wall -Wextra -Icommon -T port/link.ld test/start.S test/test.c -o build/test.elf
rv objcopy -O binary build/test.elf build/test.bin
python3 ../tools/mk_romhex.py build/test.bin build/test_rom.hex
