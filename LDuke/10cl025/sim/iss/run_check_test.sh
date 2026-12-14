#!/bin/bash
# run_check_test.sh -- LDuke: the simulator's order check (ISS_CHECK) tested: check_test.c makes each of its
# three problems once; the statistics line must show "check: 1 / 1 / 1" (or more of each). Run in sim/iss.
# (The simulator is a Windows program: WSLENV hands it the variables.)
set -e
cd "$(dirname "$0")"
TC='C:\Tools\xpack-riscv-none-elf-gcc\bin\riscv-none-elf'
rv() { cmd.exe /c "$TC-$*" 2>&1 | tr -d '\r'; return ${PIPESTATUS[0]}; }
mkdir -p out_check_test
rv gcc -march=rv32im -mabi=ilp32 -Wa,-march=rv32im_zicsr -O2 -ffreestanding -nostdlib -Wall -Wextra -I..\\..\\sw\\common \
   -T ..\\..\\sw\\port\\link.ld ..\\..\\sw\\test\\start.S check_test.c -o out_check_test\\check_test.elf
rv objcopy -O binary out_check_test/check_test.elf out_check_test/check_test.bin
python3 ../../tools/mk_romhex.py out_check_test/check_test.bin out_check_test/check_test_rom.hex
python3 ../../tools/mk_simflash.py out_check_test/check_test_rom.hex out_check_test/flash.bin
echo "100 stats" > out_check_test/check.script
echo "110 quit" >> out_check_test/check.script
ISS_CHECK=1 ISS_DEFER=1 WSLENV=ISS_CHECK:ISS_DEFER ./lduke_iss.exe ../../rtl/dk_boot.hex out_check_test/flash.bin card/ out_check_test/check.script \
    out_check_test/ 1 | grep -E "check|^D"
