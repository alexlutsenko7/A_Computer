#!/bin/bash
# build.sh -- LDoom's software: the boot ROM (rtl/dm_boot.hex) and the Doom program (ldoom_rom.hex for
# the flash's ROM area, ldoom.bin for the simulator). Run in LDoom/10cl025/sw.
# The RISC-V compiler is the Windows build of xPack's riscv-none-elf-gcc; from WSL it runs through cmd.exe.
set -e
cd "$(dirname "$0")"
TC='C:\Tools\xpack-riscv-none-elf-gcc\bin\riscv-none-elf'
rv() { cmd.exe /c "$TC-$*" 2>&1 | tr -d '\r'; return ${PIPESTATUS[0]}; }
ARCH="-march=rv32im -mabi=ilp32 -Wa,-march=rv32im_zicsr"
DOOM=../../../DOOM/linuxdoom-1.10
mkdir -p build
# id's files that LDoom replaces (port/): not compiled
SKIP="i_main.c i_system.c i_video.c i_sound.c i_net.c m_fixed.c"
DSRC=""
for f in $DOOM/*.c; do
    b=$(basename $f)
    case " $SKIP " in *" $b "*) continue;; esac
    DSRC="$DSRC $f"
done
# boot ROM: 1 KB block RAM
rv gcc $ARCH -Os -ffreestanding -nostdlib -Wall -Wextra -Icommon -T boot/boot.ld boot/start.S boot/boot.c -o build/boot.elf
rv objcopy -O binary build/boot.elf build/boot.bin
python3 ../tools/mk_boothex.py build/boot.bin ../rtl/dm_boot.hex
# id's Doom: its own C dialect, its warnings are not ours
echo $DSRC | tr ' ' '\n' | sed 's|^|"|; s|$|"|' > build/doom_src.rsp
rv gcc $ARCH -O2 -std=gnu89 -fno-strict-aliasing -DNORMALUNIX -w -Icompat -c @build/doom_src.rsp
mv -f *.o build/ 2>/dev/null || true
# the port
PSRC="port/start.S port/i_main.c port/i_system.c port/i_video.c port/i_net.c port/m_fixed.c port/syscalls.c port/ldoom_trap.c port/ldoom_con.c port/ldoom_time.c port/ldoom_files.c port/ldoom_input.c port/ldoom_menu.c port/ldoom_sound.c port/ldoom_music.c"
rv gcc $ARCH -O2 -std=gnu99 -fno-strict-aliasing -DNORMALUNIX -Wall -Wextra -Wno-unused-parameter -Icommon -I$DOOM -c $PSRC
mv -f *.o build/
OBJS=$(ls build/*.o | tr '\n' ' ')
rv gcc $ARCH -nostartfiles -specs=nano.specs -T port/link.ld -Wl,--gc-sections -Wl,-Map=build/ldoom.map $OBJS -lm -o build/ldoom.elf
rv size build/ldoom.elf
rv objcopy -O binary build/ldoom.elf build/ldoom.bin
python3 ../tools/mk_romhex.py build/ldoom.bin ../ldoom_rom.hex
# the RTL self-test (sim/tb_ldoom.sv): an image like the program's
rv gcc $ARCH -O2 -ffreestanding -nostdlib -Wall -Wextra -Icommon -T port/link.ld test/start.S test/test.c -o build/test.elf
rv objcopy -O binary build/test.elf build/test.bin
python3 ../tools/mk_romhex.py build/test.bin build/test_rom.hex
