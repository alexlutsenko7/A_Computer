#!/bin/bash
# probe.sh -- compile every kept Duke file, show each file's first errors
TC='C:\Tools\xpack-riscv-none-elf-gcc\bin\riscv-none-elf'
cd "$(dirname "$0")/build/probe"; rm -f *.o
G=../../../../../DUKE3D
FL="-march=rv32im -mabi=ilp32 -O2 -std=gnu89 -fno-strict-aliasing -DPLATFORM_UNIX -DLITTLE_ENDIAN=1234 -DBYTE_ORDER=1234 -U__INT32_TYPE__ -D__INT32_TYPE__=int -U__UINT32_TYPE__ -D__UINT32_TYPE__=unsigned -include stdint.h -w"
for f in $G/Engine/src/{cache,draw,engine,filesystem,fixedPoint_math,tiles}.c $G/Game/src/{actors,animlib,config,console,control,cvar_defs,cvars,game,gamedef,global,keyboard,menues,player,premap,rts,scriplib,sector,sounds}.c $G/Game/src/audiolib/{fx_man,ll_man,multivoc,mv_mix,mvreverb,pitch,user,usrhooks,al_midi,midi,music}.c; do
 out=$(cmd.exe /c "$TC-gcc $FL -I../../compat -I$(echo $G/Engine/src | sed 's|/|\\|g') -I$(echo $G/Game/src | sed 's|/|\\|g') -c $(echo $f | sed 's|/|\\|g')" 2>&1 | tr -d '\r' | grep -E "error" | head -${N:-3}); [ -n "$out" ] && echo "== $(basename $f)" && echo "$out"; done; ls *.o | wc -l
