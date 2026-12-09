# LDoom — id Software's Doom on the L computer

The eighth machine of the L board, **10CL025 board only** (I/O board revision 2, `ESP32/v2`, pad board on U7).
It is not a recreation of a console: it is a small computer of its own — a RISC-V CPU with 32 MB of SDRAM, a
320 × 200 frame buffer, a sound FIFO and an OPL2 FM chip — that runs **id Software's original Doom source code**
(the Linux version 1.10, GPL-2, `../../DOOM/`) with an L-specific system layer (`sw/port/`).

Doom, Doom II and Final Doom all run: the **WAD file** chosen on the SD card decides
(`DOOM1.WAD` shareware, `DOOM.WAD`, `DOOMU.WAD` Ultimate Doom, `DOOM2.WAD`, `PLUTONIA.WAD`, `TNT.WAD`). The WAD files
are the user's own (the shareware `DOOM1.WAD` may be shared unchanged); none is part of this project.

## Status (2026-12-08)

**Works on hardware** (2026-12-08, after the first try found two faults: the frame fetch's run address and bytes
from the ESP32 dropped while the WAD loaded; `docs/PLAN.md`). Verified in simulation:

- The whole program runs in the instruction set simulator (`sim/iss`, the real boot ROM and the real Doom binary,
  a model of the machine's registers): start-up messages, title screen, demos, a new game, walking and firing with
  a pad, the LDoom menu (god mode on / off, music change); about **30 frames per second** estimated at 56 MHz.
- The FPGA design runs the boot ROM and a self-test in Questa (`sim/rtl`, PASS): the program comes out of the flash
  model into the SDRAM model, cached and uncached memory, byte / half / word writes, registers, sound FIFO, frames.
- Quartus build: see `../../docs/PLAN.md` (end).
- ESP32: firmware compiles; PC test `doom_test.cpp` PASS (WAD larger than 4 MB, the game's files, Print Screen).

## Playing

The machine starts with the list of WAD files (as LNES / LMega with their games); **Enter** loads one
(about 10 s for the shareware WAD, longer for Doom II) and Doom starts. **F12** opens the list again (another WAD:
the game starts anew). Settings are kept in `LDOOM.CFG`, saved games in `D1SAVn.DSG` (shareware), `DMSAVn.DSG`,
`DUSAVn.DSG`, `D2SAVn.DSG`, `PLSAVn.DSG`, `TNSAVn.DSG`, all beside the WAD file.

### Mega Drive pads (pad board) and joysticks

All four controllers act together (both DB9 joysticks and both pads):

| Button | In the game | In Doom's menus |
|---|---|---|
| Up / Down | forward / back | choose |
| Left / Right | turn | change a setting |
| B (DB9 button) | fire | Enter (yes in a yes / no question) |
| C | use (doors, switches) | Backspace (no) |
| A | run (held) | |
| X / Z | strafe left / right | |
| Y | next weapon | |
| Start | Doom's menu (Esc) | Esc |
| **Mode, short** | **the LDoom menu** | |
| **Mode, held 2 s** | back to the machine menu (as LNES / LMega) | |

A 3-button pad has no Mode: **Start + A** opens the LDoom menu (Start alone acts when it is let go).
A DB9 joystick has one button: fire; doors open with a pad's C or the keyboard's Space.

### The LDoom menu (cheat codes)

A list of Doom's cheat codes with what they do; choosing an entry types the code for Doom:

| Code | What |
|---|---|
| TAB | automap |
| IDDQD | god mode (on / off shown) |
| IDKFA | weapons, ammunition and keys |
| IDFA | weapons and ammunition |
| IDSPISPOPD (Doom) / IDCLIP (Doom II) | no clipping (on / off shown) |
| IDDT | full map (the automap opens first) |
| IDBEHOLDV / S / I / R / A / L | invulnerability, berserk, invisibility, radiation suit, computer map, light goggles (Left / Right: which) |
| IDCHOPPERS | chainsaw |
| IDCLEVxy | warp to a level (Left / Right: which; Doom: episode and map, Doom II: map) |
| IDMUSxy | the music of a level |
| IDMYPOS | position |
| F6 / F9 | quick save / quick load |

Up / Down choose, Left / Right change a value, B (or A, C, Enter) applies, Start or Mode closes. The game pauses
while the menu is open. The codes work only in a game (Doom's own rule). On the keyboard the codes can also be typed
directly; **Home** opens the menu.

### Keyboard

Doom's own keys: arrows, Ctrl = fire, Space = use, Alt = strafe, Shift = run, 1–7 weapons, Tab automap, Esc menu,
F1–F11 (help, save, load, volume, detail, quick save, end game, messages, quick load, quit, gamma). F12 is the WAD
list and F3 the Bluetooth menu (the ESP32's), Print Screen saves the picture as `SCRNnnnn.BMP` (320 × 200) beside
the WAD, Ctrl+Alt+Del = machine menu.

## How it works

| Part | |
|---|---|
| CPU | VexRiscv RV32IM (`../../VEXRISCV/`, MIT), 56 MHz, 4 KB instruction + 4 KB data cache, the 140 Hz tick as its timer interrupt |
| Memory | 32 MB SDRAM at 112 MHz (LMega's `md_sdram.v`, unchanged); `rtl/dm_bus.v`: the CPU's line refills as run reads of 32 bytes, an 8-entry posted write FIFO, the frame fetch, the ESP32's byte port |
| Boot | `rtl/dm_boot.hex` (from `sw/boot`, 756 bytes): finds the ROM area with tag A5 5A 5A A5 in the flash, copies the program (`ldoom_rom.hex`: header + 405 KB) to SDRAM 0 and starts it; a red screen if it is missing |
| Video | `rtl/dm_video.v`: 320 × 200 doubled to 640 × 400 in 640 × 480 @ 60 Hz, two frame buffers in the SDRAM (switched after the picture), 256-colour palette, 2 × 2 ordered dither to the I/O board's 4 bits per colour; the ESP32's OSD over it |
| Sound | `rtl/dm_audio.v`: effects mixed by the CPU into a 1024-sample FIFO (11025 Hz); music: the CPU plays the MUS songs on the OPL2 (`../../JTOPL/`, GPL-3) with the WAD's GENMIDI instruments; both to the audio jack and Bluetooth (`rtl/dm_i2s.v`) |
| ESP32 | `ESP32/v2/src/doom.cpp`: the WAD into the SDRAM, the mailbox for the game's files (settings, saved games), Print Screen |
| Software | `sw/port/`: Doom's system layer (`i_*.c`), the file layer (WAD in the SDRAM, the rest through the mailbox), input, the LDoom menu, sound and music, traps (misaligned accesses emulated), the text screen; `m_fixed.c` divides in integers (no FPU) |

The memory map and every register: `sw/common/ldoom_hw.h`.

## Build

```
cd LDoom/10cl025/sw && ./build.sh       # boot ROM -> rtl/dm_boot.hex, Doom -> ../ldoom_rom.hex (RISC-V gcc through cmd.exe)
cd .. && quartus_sh --flow compile LDoom
cd ../../AMenu/10cl025 && python3 ../ep4_ce15/tools/mk_flash.py --label "L 2026-12-03"   # -> output_files/machines/LDoom_10cl025.LMC
```

Copy `LDoom_10cl025.LMC` into the card's `MACHINES` folder, install it with F12 in the machine menu, and put a
WAD file anywhere on the card.

## Tests

| | |
|---|---|
| `sim/iss/` | `ldoom_iss.exe dm_boot.hex flash.bin WAD card/ script out/ [seconds]`: the whole machine at instruction level; `play.script` starts a game, walks, uses the LDoom menu; frames as PPM, sound as WAV, OPL writes logged (`tools/mk_simflash.py` makes `flash.bin`) |
| `sim/rtl/run_sim.sh` | Questa: the boot ROM loads the self-test (`sw/test`) from the flash model: PASS / FAIL (`+define+RUN_MS=15`: it ends after 11 ms); `+define+DOOM +define+RUN_MS=n`: Doom from the SDRAM model, its start-up text |
| `sim/rtl/run_xlink.sh` | Questa: the ESP32's memory path (an SPI master sending 1 KB frames at 8 MHz -> `esp_link` / `tape_loader` -> `LDoom.v`'s bridge, its own lines -> `dm_bus`) while the video fetches: every byte arrives, the link's error flag stays clear, reads come back, every fetched picture line equals the frame: PASS |
| `ESP32_test/v2/test` | `doom_test.cpp` in `run_host_test.sh` |

## Files

| Path | Role |
|---|---|
| `LDoom.qpf/.qsf/.sdc` | Quartus project (top `LDoom`, pins as LMega) |
| `rtl/LDoom.v` | board top: PLLs, resets, remote update (KEY1, Ctrl+Alt+Del, Mode 2 s), keyboard, pads, ESP32 link (tape loader), OSD, audio pins |
| `rtl/dm_soc.v` | the computer: CPU, boot ROM, registers, address decoder |
| `rtl/dm_bus.v`, `dm_video.v`, `dm_audio.v`, `dm_i2s.v` | SDRAM side, video, sound, Bluetooth I2S |
| `rtl/dm_boot.hex` | the boot ROM (generated by `sw/build.sh`) |
| `ldoom_rom.hex` | the Doom program as the ROM area's image (generated) |
| `sw/` | `common/ldoom_hw.h`, `boot/`, `port/`, `test/`, `compat/` (two headers id's code needs), `build.sh` |
| `tools/` | `mk_font.py` (text screen font), `mk_boothex.py`, `mk_romhex.py`, `mk_simflash.py`, `hex2mem.py` |
| `sim/iss/`, `sim/rtl/` | the simulators |
