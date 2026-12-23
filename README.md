# L

**Supported hardware (since 2026-11-23): the QMTECH Cyclone 10 LP core board (10CL025) with I/O board revision 2
and the firmware `ESP32/v2`.** The first set, the Cyclone IV EP4CE15 core board with I/O board revision 1 and the
firmware `ESP32/v1`, is **no longer supported**: its FPGA and the ESP32 module without extra memory are too small
for the newer machines and functions. Everything for it stays in this repository as it was last built and tested
(sources, `ep4_ce15/` projects, `ESP32/v1`, the files in `INSTALL/`), because the book describes it; it gets no
new functions and is not built or tested any more. The `<machine>/ep4_ce15/` folders also hold the sources that the
10CL025 projects use, so they go on changing; a change there is tried on the 10CL025 only.

Retro computers in an FPGA: an Intel Cyclone 10 LP (10CL025) on a QMTECH core board, with the RAM and ROMs in the
board's SDRAM, VGA output, a USB keyboard and an ESP32 system controller (SD card loader, on-screen menus, Bluetooth
audio, Wi-Fi). A machine menu at power-up chooses the machine; the flash holds three machines at a time, installed
from machine files on the SD card:

- **LSpectrum**, a ZX Spectrum 128K with a built-in SD card tape loader that plays unmodified `.tap` / `.tzx` files,
  saves programs back to the card, and saves / loads `.z80` snapshots;
- **L64**, a Commodore 64 (PAL) with a 1541 disk drive that reads and writes `.d64` images, `.prg` / `.t64`
  loading, C64 `.tap` tapes, turbo loading and `.a64` snapshots;
- **LTari**, an Atari 800XL (**LTari 800**, 64 KB) or 130XE (**LTari 130**, 128 KB) with its own ANTIC, GTIA, POKEY
  and PIA, an SD card disk drive (`.atr`), `.xex` / `.com` programs, cartridges (`.car`) and `.a8s` snapshots;
- **LNES** (Nintendo Entertainment System), **LMega** (Sega Mega Drive), **LNext** (ZX Spectrum Next),
  **LDoom**, **LQuake**, **LDuke** (Doom, Quake II and Duke Nukem 3D on computers of their own) and **LAmiga**
  (Amiga 1200): see Features.

Status (23 December 2026): the menu and all eleven machines work on the 10CL025 core board with I/O board
revision 2 and the `ESP32/v2` firmware, tested on the board.

**Licences, what is our own work, and the complete build guide (including the C64 ROM files you have to get
yourself): [BUILDING_AND_LICENSES.md](BUILDING_AND_LICENSES.md).**

**What you get yourself (none of it is in this repository):** games and other programs; the Commodore 64 ROMs
(copyrighted: your own copies); the Spectrum Next distribution (free, from specnext.com); the game data of LDoom,
LQuake and LDuke (only the shareware / demo files `DOOM1.WAD`, the Quake II demo's `pak0.pak` and the shareware
`DUKE3D.GRP` may be passed on, the full games' files are your own bought copies); for LAmiga an **Amiga Kickstart
ROM and AmigaOS, which are copyrighted and must be bought** (Hyperion Entertainment's AmigaOS 3.2 / 3.1.4, which
come with the Kickstart ROM files, or Cloanto's Amiga Forever; or read from an Amiga you own). The free AROS ROM
also starts LAmiga.

## Features

- **ZX Spectrum 128K**: T80 Z80 core at the exact 3.5469 MHz, or 28 MHz turbo; 128 KB RAM with 7FFD paging; 128K
  ROM set and DiagROM; AY-3-8912 (JT49); beeper; Kempston joystick; 50 Hz interrupt; memory contention (128K
  timing, memory and I/O cycles; not cycle-exact) and the floating bus, so most timing-critical games and border
  effects run as on the real machine.
- **Memory in SDRAM**: own 112 MHz controller for the W9825G6KH (open-row, CAS latency 2); the CPU is stepped by a
  clock enable and simply waits when the SDRAM is busy. The screen is mirrored in block RAM for the video.
- **Video**: VGA 720x576@50 (576p) or 640x480@60, 2 bits per colour, switchable at run time.
- **USB keyboard** through a CH9350-style UART module, with machine keys: DiagROM, 50/60 Hz, reset.
- **SD card tape loader** on an ESP32 system controller (firmware in C, SPI link to the FPGA):
  - on-screen browser (folders, long names, up to 320 entries), FAT16 / FAT32;
  - plays TAP and TZX (incl. turbo blocks, pure tones, pulse sequences, direct recordings, loops, jumps, calls,
    stop blocks) T-state exact, in turbo (8x) or at normal speed;
  - saves: everything the Spectrum `SAVE`s goes into a `.tap` file on the card;
  - pause, back one block, stop;
  - **snapshots**: F2 saves the whole machine as a `.z80` (version 3, 128K) at any moment; the browser loads
    `.z80` files (versions 1-3, 48K and 128K).
- **Bluetooth audio**: the same ESP32 (WROVER-E on I/O board revision 2; `ESP32/v2/`, Arduino) takes the sound as I2S and sends it to Bluetooth
  speakers / headphones (A2DP), including old PIN-only devices; F3 opens the on-screen Bluetooth menu.
- **L64** (`L64/ep4_ce15/README.md`): VIC-II Kawari, T65 as 6510, the MiSTer SID 6581/8580 and CIAs, our bus, PLA
  and 1541 drive (T65, two VIAs, GCR on the fly from a track buffer the ESP32 fills from the `.d64`). The
  picture goes through a frame buffer in SDRAM: 800x600 at 60 Hz, or the C64's own 50 Hz (F8). Turbo loading (F6):
  CPU, CIAs and 1541 up to 4x while a motor runs. F2 snapshots (`.a64`). The C64 ROMs are not part of the project:
  the ESP32 installs your own ROM files from the SD card into the flash.
- **LNES** (`LNES/ep4_ce15/README.md`, both core boards): the Nintendo Entertainment System
  (NTSC). Own picture processor, sound and cartridge logic (mappers 0, 1, 2, 3, 4, 7, 11, 66) written from the NESdev
  documentation, T65 as the 2A03's processor. Games (`.nes`) load from the SD card; battery RAM is kept as a `.SAV` file.
  The joystick gives the directions and one button, the other pad buttons are keys.
- **LMega** (`LMega/10cl025/README.md`, Cyclone 10 LP 10CL025 board only): the Sega Mega
  Drive / Genesis from open cores (fx68k, jt12, jt89, the MiSTer Genesis video processor, T80) with our memory, video
  output (line doubler) and bus. Games (`.md`, `.gen`, `.bin`, `.smd`, up to 4 MB) load from the SD card. F8 steps through
  the video modes of a game made for 50 Hz.
- **LNext** (`LNext/10cl025/README.md`, Cyclone 10 LP 10CL025 board only): the ZX Spectrum Next. The open Spectrum Next core in its MiSTer port (`ZXNEXT/`, unchanged) with our
  memories for this FPGA, SDRAM controller, video output (line doubler) and keyboard. It starts from the SD card as a
  real Next does: the card must hold the Spectrum Next distribution (`TBBLUE.FW`, `machines`, `nextzxos` ...; not part
  of this project). The card is on the ESP32, which moves its sectors to an SD card made of logic inside the FPGA.
  The ESP32 also plays tape files (F12) into the Next's tape input for the 48K / 128K machines and, with I/O board
  revision 2, is the Next's Wi-Fi module (it answers the ESP8266 AT commands; Bluetooth audio keeps playing).
- **LDoom** (`LDoom/10cl025/README.md`, Cyclone 10 LP 10CL025 board only): id Software's Doom (the original source,
  `DOOM/`, unchanged) on a small computer of its own: a VexRiscv RV32IM CPU at 56 MHz with 32 MB of SDRAM, a
  320 x 200 picture, a sound FIFO and an OPL2 FM chip (jtopl2) for the music. Doom, Doom II and Final Doom run; the WAD
  file is yours (the shareware `DOOM1.WAD` may be shared). Pads and joysticks play it; a menu of the cheat codes.
- **LQuake** (`LQuake/10cl025/README.md`, Cyclone 10 LP 10CL025 board only): id Software's Quake II (the original
  source, `QUAKE2/`, unchanged, with a few files patched for the hardware) on a VexRiscv RV32IMF at 66 MHz with four
  drawing units in the FPGA (spans, surface blocks, models, z spans). The game data (`pak0.pak`) is yours: the demo's
  or the full game's. A loading bar shows the progress while a level loads.
- **LDuke** (`LDuke/10cl025/README.md`, Cyclone 10 LP 10CL025 board only): Duke Nukem 3D (Chocolate Duke Nukem 3D,
  `DUKE3D/`, unchanged, with a few files patched) on LQuake's computer with LDoom's OPL2 for the MIDI music and a
  drawing unit for the Build engine's walls and floors. The game data (`DUKE3D.GRP` in the card's folder `DUKE3D`)
  is yours: the shareware 1.3's or your own full game's.
- **LAmiga** (`LAmiga/10cl025/README.md`, Cyclone 10 LP 10CL025 board only): an Amiga 1200 (AGA chipset, 68020,
  2 MB chip RAM, 24 MB fast RAM) from Minimig-AGA in its MiST port with the TG68K CPU (`MINIMIG/`, unchanged).
  The ESP32 loads the Kickstart from the card (`AMIGA/KICK.ROM`), serves floppy images (`.adf`) to the drive and a
  hard disk image (`.hdf`) through the Gayle IDE port: AmigaOS 3.2 installs onto it and starts from the SD card.
  PAL or NTSC, sound, the USB mouse (or a joystick as the mouse). **The Kickstart ROM and AmigaOS are not
  included and must be bought** (Hyperion Entertainment, Cloanto's Amiga Forever); the free AROS ROM works too.
- **Machine menu** (`AMenu/ep4_ce15/`, built for the 10CL025 in `AMenu/10cl025/`): the factory image at flash 0 starts a machine through the FPGA's remote update
  block; KEY1 in a machine returns to it.
- **Fully constrained timing**: every clock and I/O constrained, timing met at all corners.

## Hardware

| Part | Notes |
|---|---|
| QMTECH Cyclone 10 LP core board (supported) | 10CL025YU256I7G, 50 MHz oscillator, W9825G6KH-6 SDRAM (32 MB), W25Q64 configuration flash |
| QMTECH Cyclone IV core board (no longer supported) | EP4CE15F23C8N, same SDRAM and flash; the first machines were built on it |
| I/O board revision 1 (own design, `Extra_PCB_CycloneIV/`; no longer supported) | 4-bit-per-colour VGA DAC, two Kempston DB9, 3.5 mm audio jack (AY + beeper, line level), USB keyboard module (UART, 3.3 V), microSD socket, sockets for the ESP32; wired to the core board's U8 |
| I/O board revision 2 (own design, `Extra_PCB_CycloneIV_R2/`; supported) | as revision 1, with everything on the board: ESP32-WROVER-E module, CP2102N USB-C console / 5 V input, CH9350L with a USB-A keyboard socket, a second USB-A (5 V for a VGA2HDMI dongle); 4 layers; same J1 to the core board's U8 |
| Pad board (own design, `Extra_PCB_Pads_U7/`, optional) | on the 10CL025 core board's second header (U7): two DB9 sockets for Sega Mega Drive pads (3 and 6 buttons) on 5 V, level shifters to the FPGA pins (74LVC245, 74HCT2G34), 84.1 x 19.5 mm; read by LNES, LMega, LDoom, LQuake, LDuke and LAmiga |
| ESP32 | system controller: the WROVER-E module on I/O board revision 2 (revision 1: an ESP32-WROOM-32 dev board on sockets): SD card, loaders, Bluetooth audio, Wi-Fi (`ESP32/v2/README.md`) |

Pin assignments: `docs/BOARD_PINOUT.md`.

## Repository layout

AMenu, LSpectrum, L64, LTari and DDR_TEST each hold one subfolder per core board: `ep4_ce15/` (QMTECH Cyclone IV EP4CE15: all sources, simulations and tools) and `10cl025/` (QMTECH Cyclone 10 LP 10CL025YU256: the Quartus project only, generated by `tools/mk_10cl025_qsf.py`; it uses the sources of `ep4_ce15/`). The 10CL025 builds are the supported ones, tested on the board; the EP4CE15 builds are kept as last built. An `L.jic` or `LUPDATE.BIN` is for one board only: `AMenu/<board>/output_files/`.

| Folder | Contents |
|---|---|
| `AMenu/ep4_ce15/` | machine menu shown at power-up (factory image); `L.cof` -> `output_files/L.jic`, the ready-to-program image with all machines |
| `LSpectrum/ep4_ce15/` | **The Spectrum**: Quartus project, `rtl/` (Verilog), `sim/` (Questa testbenches) |
| `ESP32/` | **the ESP32 firmware**, the same for all machines and both FPGA boards (loader + Bluetooth): `v2/` for I/O board revision 2 (supported), `v1/` for revision 1 (frozen); each an Arduino sketch (`v1.ino` / `v2.ino`) with its sources in `src/` |
| `ESP32_test/` | tests of the firmware: `v1/`, `v2/` with the PC tests (`test/`) and their tools (`tools/`); `v1/` also holds the hardware test sketches `ESPLinkTest/` (SPI link) and `Test_wires/` (ESP32 <-> FPGA wiring) |
| `L64/ep4_ce15/` | **The Commodore 64**: Quartus project, `rtl/` (our bus, 1541, video; Kawari VIC-II, SID, CIA, VIA), `sim/`, `tools/` (ROM image, test disk) |
| `LNES/ep4_ce15/` | **The NES**: Quartus project, `rtl/` (own PPU, APU, mappers, frame buffer), `sim/`, `tools/` (sound tables, palette); `LNES/10cl025/` the project for the other board |
| `LMega/10cl025/` | **The Sega Mega Drive** (10CL025 only): Quartus project, `rtl/` (our bus, memory, video; `rtl/genesis/` the MiSTer video processor, unchanged), `sim/` |
| `FX68K/`, `JT12/`, `JT89/` | 68000, YM2612 and SN76489 cores, from the MiSTer Genesis core, unchanged (`SOURCE.md` in each) |
| `LNext/10cl025/` | **The ZX Spectrum Next** (10CL025 only): Quartus project, `rtl/` (our memories, SDRAM, SD card link, keyboard, video), `sim/`, `tools/` |
| `ZXNEXT/` | the Spectrum Next core (MiSTer port) and the MiSTer SD card of logic, unchanged (`ZXNEXT/SOURCE.md`) |
| `LDoom/10cl025/` | **Doom** (10CL025 only): Quartus project, `rtl/` (the computer around VexRiscv), `sw/` (boot ROM, Doom's system layer), `sim/` (instruction set simulator, Questa) |
| `LQuake/10cl025/` | **Quake II** (10CL025 only): Quartus project, `rtl/` (the computer and the four drawing units), `sw/` (boot ROM, the port, `patched/` Quake II files), `sim/` |
| `LDuke/10cl025/` | **Duke Nukem 3D** (10CL025 only): Quartus project, `rtl/` (LQuake's computer, the OPL2, the drawing unit), `sw/` (the platform layer, `patched/` game files), `sim/` |
| `LAmiga/10cl025/` | **The Amiga 1200** (10CL025 only): Quartus project, `rtl/` (board top level, the ESP32's way into the core, keyboard / mouse, video with the OSD), `sim/`, `tools/` |
| `DOOM/`, `QUAKE2/`, `DUKE3D/` | id Software's Doom (linuxdoom-1.10), Quake II (3.19) and Chocolate Duke Nukem 3D sources, unchanged (`SOURCE.md` in each); no game data |
| `MINIMIG/` | Minimig-AGA (MiST port) and the TG68K CPU, unchanged (`MINIMIG/SOURCE.md`); no Kickstart |
| `VEXRISCV/`, `JTOPL/` | the VexRiscv CPUs (generated Verilog) and the jtopl2 OPL2 core, unchanged (`SOURCE.md` in each) |
| `T65/` | 6502 core (VHDL), from the MiSTer C64 core, unchanged (`T65/SOURCE.md`) |
| `tests/` | FPGA test projects: `Test_wires/fpga/` (ESP32 <-> FPGA wiring, FPGA side; the sketch is `ESP32_test/v1/Test_wires/`), `t80_fmax/`, `jtag_rig/` (testing a core board without its I/O board: keys, status and the video picture over JTAG) |
| `T80/` | Z80 core (VHDL), from the MiSTer ZX Spectrum core, unchanged (`T80/SOURCE.md`) |
| `DDR_TEST/` | stand-alone SDRAM controller + memory test (the controller used by LSpectrum): `ep4_ce15/` for the Cyclone IV EP4CE15 core board, `10cl025/` the same test for the QMTECH Cyclone 10 LP 10CL025 core board |
| `VGA_TEST/` | stand-alone VGA test (colour bars, both video modes) |
| `Extra_PCB_CycloneIV/` | **the I/O board, revision 1**: KiCad 10 project (schematic + PDF, routed 2-layer layout, project symbols / footprints), JLCPCB order files (`jlcpcb/`: Gerbers, drill, BOM, CPL), wiring to the core board (`README.md`) |
| `Extra_PCB_CycloneIV_R2/` | **the I/O board, revision 2**: KiCad 10 project (schematic + PDF, routed 4-layer layout with GND / +3V3 planes, project footprints incl. the ESP32-WROVER-E), JLCPCB order files (`jlcpcb/`), generator / routing scripts (`tools/`), `README.md` |
| `3D_case/` | **printed case** for the 10CL025 core board on the I/O board revision 2: two halves (bottom with pins through the I/O board's holes, top glued on), `case.py` (CadQuery) and the STL / STEP files in `out/`, `README.md` |
| `docs/` | design notes, user documents, data sheets (see below) |

## Building

Step by step, from the tools to the SD card: [BUILDING_AND_LICENSES.md](BUILDING_AND_LICENSES.md), section 4.
Tools: Quartus Prime 25.1std Lite (Windows) for the FPGA; Arduino (core esp32 3.3.2, `arduino-cli`) for the ESP32
(libraries: `ESP32/v2/README.md`). The scripts are written for WSL on Windows and call the Windows tools;
paths are at the top of each script.

```
cd AMenu/10cl025     && quartus_sh --flow compile AMenu          # machine menu (each machine the same way in <Machine>/10cl025)
cd LSpectrum/10cl025 && quartus_sh --flow compile LSpectrum      # -> output_files/LSpectrum.sof
cd AMenu/10cl025     && python3 ../ep4_ce15/tools/mk_flash.py   # -> output_files/L.jic, output_files/machines/*.LMC
arduino-cli compile -b esp32:esp32:esp32:PSRAM=enabled,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB -u -p COMn ESP32/v2
```

Flash layout: the menu at 0, then three machines of 2 MB each (bitstream at 0x100000 / 0x300000 / 0x500000, the
machine's ROM area 1 MB above it). `L.jic` holds LSpectrum, L64 and LTari 800; every machine, LTari 130 too, is also a
machine file that the menu installs from the SD card's `MACHINES` folder into any of the three positions (F12). The C64
ROMs are written by the ESP32 into L64's ROM area; ROMs are copied into SDRAM at every reset.
A change in `ESP32/v2/` needs only the ESP32 flashed again (or `LESP32.BIN` on the card); a change in a machine's `rtl/` a new compile and its machine file.

## Programming

Quartus Programmer, JTAG, add `AMenu/10cl025/output_files/L.jic`, tick Program/Configure, program, then
power-cycle the board. After that, `.sof` loads over JTAG are enough during development (the ROMs stay in the flash).

## Using it

The keys below are LSpectrum's; L64's (mostly the same F keys) are in `docs/L64_Keys.docx` and `L64/ep4_ce15/README.md`.

| Key | Function |
|---|---|
| F12 | tape browser (Enter plays a tape / loads a `.z80` snapshot; first line *[Save to this folder]* starts saving) |
| F2 | save a snapshot: type a name, Enter (`NAME.Z80` in the browser's current folder) |
| F12 while saving | stop saving and close the file |
| Keypad 5 / F11 | pause / continue the tape |
| Keypad - | back one block |
| F7 | stop the tape |
| F5 | memory contention and floating bus on (default) / off |
| F6 | tape speed: turbo (default) / normal |
| F8 | 60 / 50 Hz video (starts at 640x480@60; border effects line up only at 50 Hz) |
| Page Up / Page Down | browser open: page through the list; closed: move the 50 Hz frame interrupt 1/8 line to line up border effects (default 24.1, set for Aquaplane) |
| F1 held at start | the diagnostics ROM slot instead of the 128K ROM (the public image has 48K BASIC there; add DiagROM yourself with `LSpectrum/ep4_ce15/tools/mk_roms48k.py`) |
| KEY0 (board) | reset everything |
| Ctrl+Alt+Del, KEY1 (board) | back to the machine menu (Ctrl+Alt+Del when released) |

Loading: `LOAD ""` (or *Tape Loader* in the 128K menu), F12, choose the file, Enter.
Saving: F12, *[Save to this folder]*, type a name, Enter, then `SAVE` on the Spectrum as often as you like; F12 ends.
Snapshot: F2 at any moment, type a name, Enter; load it later from the F12 browser.
SD card: FAT32 or FAT16 (not exFAT).

At power-up the machine menu (`AMenu/ep4_ce15/`) appears: Up/Down + Enter, the digit, or a joystick starts a machine.

The complete key list with step-by-step usage is in `docs/LSpectrum_Keys.docx`.

## Testing

```
bash ESP32_test/v2/test/run_host_test.sh       # PC: FAT reading/writing, every TAP/TZX signal vs a Python reference, saving, .z80
bash LSpectrum/ep4_ce15/sim/run_esp_link_sim.sh           # RTL: loader hardware driven over the SPI link by an ESP32 model
bash LSpectrum/ep4_ce15/sim/run_sim.sh                    # RTL: whole machine boots the 128K ROM
bash LSpectrum/ep4_ce15/sim/run_snap_sim.sh               # RTL: snapshot freeze / restore with the real T80
bash LSpectrum/ep4_ce15/sim/run_cont_sim.sh               # RTL: memory contention (NOPs per line in contended RAM: 57 / 41)
bash LSpectrum/ep4_ce15/sim/run_float_sim.sh              # RTL: floating bus (IN A,(FF) against Fuse's 128K rule)
bash LSpectrum/ep4_ce15/sim/run_floatgame_sim.sh          # RTL: a .z80 game's floating-bus sync vs Fuse (default Sidewize)
bash AMenu/ep4_ce15/sim/run_sim.sh                        # RTL: machine menu with a model of the remote update block
bash L64/ep4_ce15/sim/run_sim.sh ROMIMAGE.mem         # RTL: whole C64 boots to READY (your own ROM image); +define+DISK: 1541 directory
bash L64/ep4_ce15/sim/run_gcr_sim.sh                  # RTL: 1541 GCR encoder / decoder
```

The PC tests need a Windows gcc (w64devkit); the simulations need Questa (Intel FPGA Starter Edition).

## Documentation

| Document | Contents |
|---|---|
| `docs/LSpectrum_Architecture.docx` | architecture of the whole machine: block diagram, clocks, memory, video, tape loader, pins, timing |
| `docs/LSpectrum_Keys.docx` | all keys and usage cases |
| `docs/LSpectrum_FKeys.docx` | short sheet of the F keys |
| `docs/L_Build_and_Install.docx` | step by step: building the three FPGA images, the one .jic, programming, the ESP32, the SD card and its ROM files, how the ROMs are used |
| `docs/L64_Keys.docx` | the machine menu and L64: all keys, the C64 keyboard layout, usage cases (ROMs, disk, tape, snapshots, 60 / 50 Hz) |
| `docs/SD_TAPE_LOADER.md` | SD tape loader: design, registers, firmware, saving, snapshots |
| `docs/SDRAM_CONTROLLER.md`, `docs/SDRAM_TUTORIAL.md` | the SDRAM controller in detail, and an SDRAM tutorial |
| `docs/T80_CEN_ANALYSIS.md` | running the T80 from a clock enable at 112 MHz |
| `docs/BOARD_PINOUT.md` | core board headers and the I/O board wiring |
| `docs/KNOWN_ISSUES.md` | open issues and limitations |
| `docs/L_User_Manual.docx` | user manual: connecting, the machine menu, choosing the machines, the SD card, keys of every machine; in ten languages in `docs/manuals/doc/` |
| `docs/L_Third_Party.docx` | every external core and library: origin, licence, how much of it is used |
| `docs/PLAN.md` | design decisions and development log |

## Licences

The project's own files are under the MIT licence (`LICENSE`). Third-party parts keep their own licences:

| Part | Licence |
|---|---|
| `T80/` (Z80 core, Daniel Wallner; Sorgelig) | BSD-style, see the file headers |
| `T65/` (6502 core, Daniel Wallner et al.) | BSD-style, see the file headers |
| `LSpectrum/ep4_ce15/rtl/jt49/` (AY-3-8910 core, Jose Tejada) | **GPL-3**: a bitstream that includes it is a GPL-3 work |
| `L64/ep4_ce15/rtl/vicii/` (VIC-II Kawari, Randy Rossi) | **GPL-3** |
| `L64/ep4_ce15/rtl/via/` (VIA 6522, Gideon Zweijtzer) | **GPL-3** |
| `L64/ep4_ce15/rtl/sid/`, `L64/ep4_ce15/rtl/cia/` (MiSTer C64 core) | CERN-OHL-S v2 (`sid_dac.sv`, `sid_filter.sv`) and GPL (the MiSTer C64 core) |
| `FX68K/` (68000, Jorge Cwik), `JT12/`, `JT89/` (YM2612, SN76489, Jose Tejada) | **GPL-3** |
| `LMega/10cl025/rtl/genesis/` (Mega Drive video processor: Gregory Estrade, Till Harbaum, Alexey Melnikov, György Szombathelyi) | BSD-style, see the file headers and `SOURCE.md` |
| `ZXNEXT/rtl/` (ZX Spectrum Next core: Alvin Albrecht, Victor Trucco, Fabio Belavenuto; MiSTer port Alexey Melnikov), `LNext/10cl025/rtl/next_sdram.v` (after the port's SDRAM controller) | **GPL-3** (the controller: GPL-2 or later) |
| `ZXNEXT/sys/sd_card.sv` (Till Harbaum, Sorgelig) | LGPL-3 |
| `DOOM/` (Doom, id Software), `QUAKE2/` (Quake II, id Software) and `LQuake/10cl025/sw/patched/` (changed Quake II files) | **GPL-2** (Quake II: GPL-2 or later): the LDoom and LQuake programs (`ldoom_rom.hex`, `lquake_rom.hex`) are GPL-2 works |
| `DUKE3D/` (Chocolate Duke Nukem 3D: 3D Realms, Apogee Software, Fabien Sanglard and contributors) and `LDuke/10cl025/sw/patched/` | **GPL-2 or later**; the Build engine files: Ken Silverman's Build licence (`DUKE3D/BUILDLIC.TXT`: free of charge, no commercial use) |
| `MINIMIG/` (Minimig-AGA, MiST port: Dennis van Weeren, Rok Krajnc and others) | **GPL-3 or later**; `MINIMIG/rtl/tg68k/` (TG68K, Tobias Gubener) LGPL-3 |
| `VEXRISCV/` (VexRiscv, Spinal HDL contributors) | MIT (`VEXRISCV/LICENSE`) |
| `JTOPL/` (jtopl2 OPL2 core, Jose Tejada) | **GPL-3** |
| Doom WAD files, Quake II pak files, Duke Nukem 3D GRP files (game data) | **not included**: the shareware `DOOM1.WAD`, the Quake II demo's `pak0.pak` and the shareware `DUKE3D.GRP` are free to share unchanged; the full games' files you get yourself (your own bought copies) |
| Amiga Kickstart ROM, AmigaOS / Workbench | **not included**: copyrighted, to be bought (Hyperion Entertainment, Cloanto's Amiga Forever) or read from your own Amiga; put on the SD card as `AMIGA/KICK.ROM` |
| Spectrum Next firmware, ROMs and NextZXOS (`TBBLUE.FW`, `machines/`, `nextzxos/`) | **not included**: get the distribution from specnext.com and copy it to the SD card |
| `ESP32/v2/` uses ESP32-A2DP (Phil Schatzmann) | Apache-2.0 (library, not included) |
| ROM images in `LSpectrum/ep4_ce15/roms48k.hex` and `LSpectrum/ep4_ce15/sim/roms.mem` | ZX Spectrum 128 ROMs (c) Amstrad, distributed for emulator use with permission, copyright messages unchanged. Retroleum's DiagROM is not included (its licence is not known): the published image has a copy of the 48K BASIC ROM in that slot; `LSpectrum/ep4_ce15/tools/mk_roms48k.py` builds the image with your own copy |
| `LTari/ep4_ce15/roms/` (AltirraOS, Altirra BASIC, Avery Lee) | permissive notice: copying and distribution permitted, notice preserved |
| Commodore 64 / 1541 ROMs | **not included**: copyrighted; bring your own (`L64/ep4_ce15/README.md`) |
| `Extra_PCB_CycloneIV/Extra_PCB_CycloneIV.pretty/` and `Extra_PCB_CycloneIV_R2/Extra_PCB_CycloneIV_R2.pretty/`: footprints adapted from the KiCad libraries (D-Sub 15 HD, pin headers); revision 2's ESP32-WROVER-E footprint is own work from Espressif's land pattern | CC-BY-SA 4.0 with the KiCad library exception (designs made with them, the board files and Gerbers included, are not bound by it); the rest of the boards is MIT |

Because of the GPL-3 parts, the LSpectrum, L64, LMega, LNext, LDoom, LDuke and LAmiga bitstreams (and `L.jic`, and their machine files) are GPL-3 works;
the LDoom, LQuake and LDuke programs (in their machine files) are GPL-2 works (LDuke's with the Build engine under Ken Silverman's licence). Details, the
notices the BSD-style cores require, and what was changed in external code: [BUILDING_AND_LICENSES.md](BUILDING_AND_LICENSES.md);
how much of each part is used: `docs/L_Third_Party.docx`.
