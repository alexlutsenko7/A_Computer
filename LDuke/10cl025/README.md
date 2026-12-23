# LDuke — Duke Nukem 3D on the L computer

The tenth machine of the L board, **10CL025 board only** (I/O board revision 2, `ESP32/v2`, pad board on U7).
It is LQuake's computer (a RISC-V CPU with a floating point unit at 66 MHz, 32 MB of SDRAM at 132 MHz, a
320 × 200 frame buffer, a sound FIFO) with LDoom's OPL2 FM chip and a drawing unit for the Build engine, running **Chocolate Duke Nukem 3D** (`../../DUKE3D/`: 3D Realms' Duke Nukem 3D source code of 2003, GPL-2,
with Ken Silverman's Build engine under his Build licence) with an L-specific platform layer (`sw/port/`).

The game data is the user's own **DUKE3D.GRP** in the SD card's folder `DUKE3D` (the shareware 1.3, the full
1.3D or the Atomic Edition); none is part of this project. The shareware GRP may be shared unchanged.

## Status (2026-12-23)

**Works on hardware** (user, 2026-12-23): the faster version in this folder, tested on the board. (The first
version, 2026-12-12, ran on LDoom's computer at about 10 frames per second.) The faster version is LQuake's computer (RV32IMF, 8 KB caches,
66 MHz) and the drawing unit `rtl/dk_accel.v`, which draws the engine's three busiest loops: wall columns
(`vlineasm4`), masked wall columns (`mvlineasm4`) and floor / ceiling rows (`hlineasm4`), more than half of the
CPU's time before. Verified before the board:

- the unit's C model (`sim/model`) against the engine's own three loops: 60,000 random cases, every byte and the
  column places the same;
- the game in the instruction set simulator with the unit's model (`sim/iss`): E1L1 and E1L2 .. E2L1 by the cheat
  menu's warp, pictures right; about **33 frames per second** in E1L1 (before: about 10); the order check
  (`ISS_CHECK`, with `ISS_DEFER`: commands done as late as the FIFO allows) finds nothing;
- the unit's RTL (`sim/rtl/run_sim.sh`) through LQuake's `lq_bus`, `md_sdram` and the SDRAM model against the C
  model: 3 x 8 phases, 3 MB compared, no difference;
- the whole computer (`sim/rtl/run_machine.sh`, PASS): the self-test (`sw/test`) through the boot ROM, the CPU and the
  unit's registers;
- Quartus: 17,390 LEs (71 %), 63 % of the memory bits, timing clean with fitter seed 3 (worst setup +0.106 ns,
  hold +0.135 ns), fully constrained; machine file `AMenu/10cl025/output_files/machines/LDuke_10cl025.LMC`.

The machine keeps its ID ("LDK1"), core ID 444B_0001 and tag byte C3; ESP32: `ESP32/v2/src/duke.cpp` (a copy of
LQuake's `quake.cpp` for the folder DUKE3D), unchanged.

## Playing

Put the folder `DUKE3D` with `DUKE3D.GRP` on the card, copy `LDuke_10cl025.LMC` into the card's `MACHINES`
folder and install it with F12 in the machine menu. The game starts with its own intro; its settings are
`DUKE3D.CFG`, its saved games `GAMEn.SAV`, both written into the folder `DUKE3D`.

### Mega Drive pads (pad board) and joysticks

All four controllers act together (both DB9 joysticks and both pads). The buttons are the game's own default keys:

| Button | In the game | In the game's menus |
|---|---|---|
| Up / Down | forward / back | choose |
| C held + Up / Down | look up / down (the view comes back when let go) | |
| Left / Right | turn | change a setting |
| B (DB9 button) | fire | Enter |
| C | open (doors, switches) | Esc (back) |
| A | jump | Enter |
| X | crouch | |
| Y | next weapon | |
| Z | run (held) | |
| Start | the game's menu (Esc) | Esc |
| **Mode, short** | **the LDuke menu** (cheat codes) | |
| **Mode, held 2 s** | back to the machine menu (as LNES / LMega / LDoom) | |

### The LDuke menu (cheat codes)

A list of the game's cheat codes; choosing one types it for the game ("DN" and the code, one key a frame):
god mode (KROZ), everything (STUFF), weapons, inventory (ITEMS), keys, no clipping (CLIP), third person view
(VIEW), whole map (SHOWMAP), steroids (HYPER), warp to a level (SCOTTY: Left / Right choose episode and level),
quick save (F6) / quick load (F9). Up / Down choose, B (or A, C) applies, Start or Mode closes. The codes work
only in a game, not on the hardest skill (the game's own rules). On the keyboard the codes can be typed directly.

### Keyboard

The game's own keys (arrows, Ctrl fire, Space open, Alt strafe, Shift run, A jump, Z crouch, 1–0 weapons,
Enter inventory, Tab map, Esc menu, F1–F11; Page Up / Page Down look up / down, Home / End aim up / down, keypad 5 centres the view). F3 is the Bluetooth menu (the ESP32's), so the game's load screen is
reached through its menu (Esc) or with F9 (quick load). Print Screen saves the picture as `SCRNnnnn.BMP`
(320 × 200) in the folder DUKE3D; Ctrl+Alt+Del = machine menu.

## How it works

| Part | |
|---|---|
| Machine | LQuake's (`rtl/LDuke.v` = LQuake's top with core ID 444B_0001; `rtl/dk_soc.v` = LQuake's `lq_soc` with the ID "LDK1", LDoom's OPL2 (`rtl/dk_audio.v`, retimed for 66 MHz) and the drawing unit; LQuake's `lq_bus`, `lq_cache`, `lq_pll` and LDoom's `dm_video`, `dm_i2s` used from their folders; CPU `../../VEXRISCV/VexRiscvLQ.v` (RV32IMF, 8 KB caches)) |
| Drawing unit | `rtl/dk_accel.v`: a FIFO of 256 64-bit commands (two register writes each; parameters through a window of 20 registers), a state machine of about 8 clocks per pixel, an 8 KB texel cache and an 8 KB shade table cache (`lq_cache`), the pixel bytes collected into words for `lq_bus`'s write FIFO, a copy of 32-byte lines (the finished picture into the frame the video shows). `sw/port/dk_accel.c` sends the commands (a parameter only when it changed); `sw/patched/draw.c` calls it from the three loops. Inside `drawrooms()` the CPU and the unit draw at the same time (walls, floors and the sky do not overlap; the CPU waits at its end); everything drawn later (sprites, masked walls, the status bar, menus) paints over, so there the CPU waits for each command. The unit's caches are emptied at each `drawrooms()` and after a tile is loaded; after a picture drawn into a tile (camera screens) the CPU reads 8 KB of other memory, which replaces its data cache's lines. The game draws through the uncached view of the SDRAM. (Wrappers by the linker: `--wrap=drawrooms,TILE_MakeAvailable,setviewback`.) |
| Program | `sw/`: Chocolate Duke3D's files compiled unchanged from `../../DUKE3D/` (the RISC-V compiler, `int32_t` made `int` as on the PC, `-fcommon`), four changed copies in `sw/patched/`, the platform layer in `sw/port/` |
| Files | `sw/port/dk_files.c` (after LQuake's): the C library's open / read / lseek / write through the ESP32's mailbox (READ_AT, WRITE, DELETE, LIST). DUKE3D.GRP (26 MB) stays on the card: the engine reads its pieces when it needs them |
| Video | `sw/port/dk_display.c` (replaces the SDL `display.c`): the engine draws into a buffer of its own through the uncached view (the game draws the status bar only when it changes), the drawing unit copies the picture into the frame buffer not shown; the palette (0..63) to the video's 8 bits; the 120 Hz game clock from the microsecond counter |
| Input | `sw/port/dk_input.c`: the USB keyboard's codes as PC scan codes (set 1) to the game's keyboard handler; pads and joysticks as the game's keys; `dk_menu.c` the cheat menu |
| Sound | `sw/port/dk_sound.c` (replaces `dsl.c`): Apogee's mixer (`multivoc.c`) at 11025 Hz into the FIFO from the 140 Hz tick; `patched/mv_mix.c` mixes in integers (Chocolate's mixer used doubles, made for LDoom's CPU without an FPU), `patched/mvreverb.c` without the reverb (all doubles) |
| Music | `sw/port/dk_music.c` (the game's `MUSIC_*` calls; replaces SDL_mixer): Apogee's MIDI player (`patched/midi.c`) and AdLib driver (`al_midi.c`, unchanged) with the game's D3DTIMBR.TMB instruments on the machine's OPL2 (`dk_opl.c`: the AdLib's ports), scheduled by `dk_task.c` (Apogee's task_man on the tick) |
| ESP32 | `ESP32/v2/src/duke.cpp`: the game's files in the card's folder DUKE3D, Print Screen |

The changed copies (`sw/patched/`, each change marked "LDuke"):

- `draw.c`: `vlineasm4`, `mvlineasm4` and `hlineasm4` hand their work to the drawing unit (`g_ui32_dk_units`; a
  build with `-DDK_UNITS_START=0` draws everything with the CPU).
- `midi.c`: one `static` taken off (its header declares the function without; GCC refuses the mix).
- `filesystem.c`: the GRP is not read whole for its CRC at the start (26 MB through the ESP32 would take over a
  minute); the known GRPs' CRCs by their sizes (the game identifies the version from the files inside).
- `mv_mix.c`, `mvreverb.c`: integer mixing, no reverb (above).

The program is built for RV32IMF (`-march=rv32imf_zicsr -mabi=ilp32f`) with `-ffunction-sections`: the 110 hottest
functions are placed where they collide least in the 8 KB direct-mapped instruction cache (`sw/mk_hot.py`, LQuake's
tool, from the profile `sw/port/dk_hot.prof`; instruction cache misses -37 %, frames +5 % in the simulator). To make
the profile again: a simulator run of a build without it, script lines `profon` .. `profsave NAME` (also writes
`pctrace.bin`), then `python3 mk_hot.py profile PROF PCTRACE SYMS` (SYMS: `nm -n -S --defined-only` of that build); `start.S` turns the FPU on and saves the
float registers the C code may change (and fcsr) in the trap entry. `premap.c` is compiled without optimisation (as Chocolate Duke3D's own build does): it waits for a sound in a loop
on a variable the sound interrupt changes but that is not `volatile`.

Memory (SDRAM, 32 MB): the program from 0 (0.9 MB code and data, then 3.2 MB bss), the C library's heap up to
0x1EC0000 (the art cache: the whole art, about 9 MB, the sounds, the maps), the stack below 0x1F00000, the two
frame buffers at 0x1F00000 / 0x1F10000, the mailbox and the file buffer from 0x1F20000. The map and every
register: `sw/common/lduke_hw.h`.

## Build

```
cd LDuke/10cl025/sw && ./build.sh       # boot ROM -> rtl/dk_boot.hex, the game -> ../lduke_rom.hex (RISC-V gcc through cmd.exe)
cd .. && quartus_sh --flow compile LDuke  # fitter seed 3 in LDuke.qsf
cd ../../AMenu/10cl025 && python3 ../ep4_ce15/tools/mk_flash.py    # -> output_files/machines/LDuke_10cl025.LMC
```

## Tests

| | |
|---|---|
| `sim/model/` | `dk_accel_model.c`: the drawing unit in C (what each command does, an estimate of its clocks); `model_test.exe [cases] [seed]` (`gcc -O2 -o model_test.exe model_test.c dk_accel_model.c`): the model against the engine's own three loops (copied unchanged) on random cases |
| `sim/rtl/` | `run_sim.sh [PHASES] [COMMANDS] [SEED]`: `rtl/dk_accel.v` through LQuake's `lq_bus`, `md_sdram` and the SDRAM model on random vectors from the model (`mk_vec.c`: textures written anew between phases, each phase starting with a flush), the frame and the copy compared; `run_machine.sh [+define+RUN_MS=n]`: the whole computer (`tb_lduke.sv`) runs the self-test `sw/test` from the flash model (PASS after about 13 ms; `+define+RUN_MS=20`) |
| `sim/iss/` | `lduke_iss.exe dk_boot.hex flash.bin CARD/ SCRIPT out/ [seconds]` (gcc from w64devkit: `gcc -O2 -o lduke_iss.exe lduke_iss.c ../model/dk_accel_model.c -lm`): the whole machine at instruction level (RV32IMF, 8 KB caches, 66 MHz, the drawing unit's model running beside the CPU); CARD = a folder like the card's DUKE3D (with a GRP, not in the project); `boot.script` the start-up, `play.script` the menus, a new game, walking and firing; frames as PPM, sound as WAV, OPL writes logged; script lines `profon` / `profsave NAME` write the cycles per instruction word of the first 4 MB (map them to functions with the ELF's symbols); the statistics show the program counter, float operations, the unit's busy clocks, pixels, line fills and the CPU's waits for it (`tools/mk_simflash.py lduke_rom.hex sim/iss/flash.bin` makes the flash image). Environment (a Windows program: name the variables in `WSLENV`): `ISS_DEFER` keeps the unit's commands in a queue of the FIFO's depth until it is full or the CPU waits; `ISS_CHECK` checks the order of the CPU's and the unit's memory accesses (the unit over a newer CPU store, a byte the CPU read before the unit wrote it, a stale cached load); `run_check_test.sh` makes each problem once (`check_test.c`) |
| `ESP32_test/v2/test` | the LQuake file service's host test covers the same code (`duke.cpp` is a copy) |

## Files

| Path | Role |
|---|---|
| `LDuke.qpf/.qsf/.sdc` | Quartus project (top `LDuke`, LDoom's pins; the .sdc is LQuake's) |
| `rtl/LDuke.v`, `rtl/dk_soc.v`, `rtl/dk_audio.v`, `rtl/dk_accel.v` | the board top, the computer, the sound (FIFO + OPL2), the drawing unit |
| `rtl/dk_boot.hex`, `lduke_rom.hex` | the boot ROM and the program image (generated by `sw/build.sh`) |
| `sw/common/lduke_hw.h` | memory map, registers, mailbox, the flash image (tag A5 5A C3 3C) |
| `sw/port/` | the platform layer (above); `dk_accel.c` / `.h` the drawing unit's calls; `dk_trap.c`, `dk_con.c`, `dk_time.c` are LDoom's |
| `sw/patched/` | the five changed copies |
| `sw/test/` | the self-test for `sim/rtl/run_machine.sh` (memory, registers, the drawing unit) |
| `sw/compat/` | headers the kept files need: a stand-in `SDL.h` / `SDL_mixer.h`, `dirent.h`, `conio.h` / `dos.h` (the AdLib's ports), `sys/uio.h`, `string.h` / `stdlib.h` (newlib's `strlwr`, `strupr`, `itoa` hidden: the game has its own) |
| `sim/iss/`, `sim/model/`, `sim/rtl/` | the simulator, the unit's C model and its test, the RTL tests |

## Not done

- The reverb (Duke's echo in some areas) is left out.
- Speed: sloped floors (`slopevlin`) and the wall edges (`vlineasm1`, `prevlineasm1`) are still drawn by the CPU.
- Multiplayer (the network code is the dummy one).
