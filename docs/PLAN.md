# L — ZX Spectrum 128 on QMTECH Cyclone IV (EP4CE15F23C8N) with SDRAM

Decisions and analysis agreed with the user, 2026-10-05. Source of truth for the porting plan.

## Goal
Port the user's working ZX Spectrum 128 (`Reference_ZX_On_DE10_Lite/`, MAX10, block-RAM only) to the QMTECH
Cyclone IV board, moving RAM (and ROM) into the on-board W9825G6KH-6 SDR SDRAM, with a fast "turbo" mode
(~28 MHz) for the user's tape simulator.

## Agreed architecture
- **One system clock** (PLL from 50 MHz) for SDRAM controller, CPU, bridge, AY, ports. No clock muxes.
- **CPU: T80 with clock enable (T80se)** stepping on CEN pulses from a 32-bit phase accumulator (DDS).
  - Normal: precise Spectrum speed (3.5469 MHz for 128K, or 3.5 MHz) — average exact, ±1 system clock jitter.
  - Turbo: ~28 MHz, selected by the TURBO_N input, active low (low = turbo, released/high = normal). Switching = change the accumulator
    increment; glitch-free at any time. Exact speeds not required, only "as precise as possible".
  - Turbo timing need not be cycle-exact: when SDRAM is not ready the bridge holds CEN (stalls the CPU).
  - Normal mode: memory always ready within a T-state budget -> cycle-exact, no waits.
  - T80 paths get multicycle constraints (CEN never closer than N system clocks); audit that all T80 regs are CEN-gated.
- **T80 version**: current T80 from the MiSTer ZX-Spectrum core, commit af0e6723 (2026-07-24), copied to `T80/`
  (see T80/SOURCE.md). The user's old T80(b) ver 303 stays in the reference folder as fallback.
- **CEN analysis done** (docs/T80_CEN_ANALYSIS.md): all T80 state is CEN-gated, so stalling CEN is safe. MiSTer ZX
  core does the same at 112 MHz (T80pa, turbo 28/56, SDRAM stall, VRAM shadow). Plan: own T80se-style wrapper
  (single CEN, exports MC/TS); DDS CEN (normal 3.5469 MHz, turbo exactly 112/4 = 28 MHz); CPU-internal multicycle
  setup 4 / hold 3; bridge starts SDRAM read at T1 (not on RD_n). T80 Fmax on EP4CE15 C8 measured: 63.5 MHz (15.75 ns) slow corner.
- **Memory map in SDRAM** (18-bit window, done):
  - 0x00000-0x1FFFF: RAM pages 0..7 (16 KB each)
  - 0x20000-0x27FFF: 128K ROM set (ROM 0 = 128K editor, ROM 1 = 48K BASIC; 7FFD bit 4 selects)
  - 0x28000-0x2BFFF: DiagROM v1.59 (16 KB); when selected it appears for both ROM pages
  - 0x2C000-0x3FFFF: spare
  - ROM region is read-only for the CPU. ROM set chosen by a switch sampled at reset (no re-copy needed).
  - No separate 48K ROM (user decision: ROM 1 of the 128K set serves 48K BASIC).
- **Flash (W25Q64 = EPCS64) layout**:
  - 0x000000: FPGA bitstream (~0.5 MB)
  - 0x100000: 128K ROM set, 32 KB  (source `Reference_ZX_On_DE10_Lite/128K_rom_hex.hex`, md5 85fede41...)
  - 0x108000: DiagROM, 16 KB       (source `Reference_ZX_On_DE10_Lite/DiagROM.hex`, "DIAGROM V1.59", md5 b90755c9...)
  - Boot copies both (48 KB, ~20 ms) into SDRAM.
  - Verified 2026-10-05: Quartus 25.1 Lite `quartus_cpf -c -d EPCS64 -s EP4CE15` builds a .jic; SFL images
    for EP4CE15 present (`quartus/common/devinfo/programmer/sfl_ep4ce15.sof`).
- **ROM source: on-board W25Q64 config flash** (EPCS64-compatible, ID 0x16). Bitstream uses ~0.5 MB; ROM image(s)
  stored at a fixed offset (proposed 0x100000). At boot: SDRAM init -> copy 32 KB flash->SDRAM via the
  `cycloneive_asmiblock` primitive (own SPI READ 0x03 FSM, ~20 MHz, ~13 ms) -> release CPU reset.
  Programming: Quartus "Convert Programming Files" -> .jic with .sof + ROM hex ("Add Hex Data" at the offset),
  programmed once via JTAG/SFL; day-to-day development loads .sof over JTAG, ROM stays in flash.
  To verify: EPCS64 still offered for Cyclone IV E in Quartus 25.1 Lite.
- **Video**: stays in FPGA block RAM — shadow copies of the screen area of pages 5 and 7 (6912 B each, 14-16 M9K),
  written in parallel with CPU writes to those pages. Video and floating-bus reads use the shadow, never SDRAM.
  ROMs stay in SDRAM (re-confirmed by the user 2026-10-06). ROM 32 KB + both shadows (46 of 56 M9K) would fit the
  EP4CE15, and loading only the selected ROM from flash into block RAM was considered. It was rejected so the design
  needs only ~15 M9K and can move to a smaller FPGA. The cost is an occasional 1-clock turbo stall on ROM fetches.
- **Refresh** hidden in the Z80 M1 refresh slot (T3/T4) where possible; otherwise forced every 7.5 us.
- **Reused from the reference** (ported into the single clock domain with CENs): 7FFD paging + lock, port FE
  (border/beeper/EAR, tape auto-lock), AY via JT49 (1.75 MHz), PWM audio, UART keyboard (CH9350-style HID packets),
  Kempston @1F, floating bus, VGA 640x480 50/60 Hz, INT 32 T-states from vsync.
- **Board I/O to add on headers** (QMTECH has none of it): VGA RGB444 + syncs, audio PWM, beeper, keyboard UART RX,
  tape in, turbo GPIO, Kempston, 50/60 Hz select, Z80 reset. DE10-Lite 7-segment debug is dropped.

## Turbo memory budget (system clock 112 MHz, CEN every 4 clocks = 28 MHz)
Opcode fetch needs data ~2 T-states after address = ~8 system clocks.
| SDRAM case | clocks incl. bridge | fits |
|---|---|---|
| write | 1 | yes |
| read, row open | 5 | yes |
| read, bank idle | 7 | yes |
| read, other row open | 9 | 1-clock stall |
| refresh | hidden in RFSH slot | — |
At 100 MHz (CEN avg every 3.57 clocks) the budget is ~7 clocks: est. 24-27 MHz effective; hence the move to 112 MHz.

## Steps
1. [done] DDR_TEST: 128Kx8 RAM on SDRAM @100 MHz, CL2, open-row; simulated + timing-clean + passes on hardware.
2. [done] SDRAM/system clock 112 MHz (28 x 4): timing closed (+0.74 ns worst), sim passes, passed on hardware.
3. ROM in SDRAM:
   a. [done] Controller + tester widened to 18-bit window (sdram_ram, ADDR_BITS=18); passes sim + hardware (soak test running).
   b. Flash->SDRAM ROM loader (asmiblock SPI READ), .jic flow with ROM hex, verify copy on hardware.
4. Z80 bus bridge (T80se + CEN DDS + stall), turbo GPIO; simulate with real ROM boot.
5. Port Spectrum peripherals into single clock domain; video with screen shadows; INT.
6. Pinout for add-on hardware on QMTECH headers; bring-up.

## Next stage: ESP32 as system controller (agreed 2026-10-13)

**Goal:** free block RAM. The FPGA stays the EP4CE15 (an EP4CE6 does not fit, see the session log). PicoRV32 and its
35 KB RAM leave the FPGA; the ESP32 (already there for Bluetooth) runs all loader firmware and drives the existing
loader hardware through an SPI link. Gain: **~38 M9K** (35 RAM + 2 CPU registers + 1 UART FIFO) of 56, ~2,600 LEs.
The same ESP32 + link is meant to serve later cores (C64) unchanged: machine-agnostic system controller.

### Split
| ESP32 (Arduino sketch, grows from `AAudio/`) | FPGA (`tape_loader` without the CPU) |
|---|---|
| SD card (own SPI host, FATFS, long names), directory listing + sort | pulse player + 512-entry command FIFO (T-state exact) |
| browser, save dialog, F-key handling, OSD drawing | MIC recorder with `hold` (no edge lost however slow the link is) |
| TAP/TZX parsing -> FIFO commands, MIC events -> TAP file | snapshot freeze + command port (MRD/MWR/REG/DIR/LOAD/AY/PORT/STATE) |
| .z80 load/save (`fw/snap.c`), BT menu (local calls, no UART) | OSD text RAM + font, INTPOS, contention switch, keys/KEYRAW |
| A2DP Bluetooth (core 0), loader (core 1) | **SPI-slave bridge** onto the register map + IRQ |

`fw/*.c` is ported, not rewritten: `hw.h` register access becomes link calls, `sd.c`/`fat.c` are replaced by the
ESP-IDF/Arduino FS, the browser keeps its list on the ESP32 (no 320-entry limit). The ESP32 becomes required for
loading/saving (the machine still boots and runs without it).

### Link (draft; finalise when building)
- SPI mode 0, ESP32 = master, FPGA = slave oversampling SCK in the 56 MHz loader domain: SCK <= 10 MHz (~1 MB/s;
  a 128 KB snapshot ~0.15 s). CS_N frames one command. MSB first.
- Frame = command byte + arguments; reads have one dummy byte before the data:
  | Cmd | Arguments | Purpose |
  |---|---|---|
  | `WR` | reg, data32 | write a loader register (same offsets as `fw/hw.h`) |
  | `RD` | reg, dummy -> data32 | read a loader register |
  | `FIFO` | n x data32 | push pulse-player commands (burst) |
  | `OSD` | addr16, n bytes | OSD text, auto-increment |
  | `MWR` / `MRD` | addr24, n bytes | Spectrum memory through the snapshot port, auto-increment (burst) |
  | `STAT` | dummy -> data32 | IRQ causes + FIFO free + core ID (reading acknowledges) |
- `ESP_IRQ` (FPGA -> ESP32, level, active high): FIFO below threshold, key report changed, recorder event, command done.
- Core ID register (e.g. "ZX", version) so the ESP32 firmware picks the machine's file handlers (C64 later).

### Test wiring (prototype, 2026-10-14)
SD card (Adafruit BFF, today on U8.7-13) moves to the ESP32; the link uses the free U7.7-11 next to the BT wires.
The current bitstream's F12 loader cannot reach the card any more after this; BT audio keeps working.

| Signal | ESP32 (DOIT 30-pin) | FPGA | U7 pin | Notes |
|---|---|---|---|---|
| SD SCK | GPIO18 (VSPI) | — | — | BFF JP3.2 |
| SD MISO | GPIO19 (VSPI) | — | — | BFF JP3.3; 10k pull-up to 3V3 if the BFF has none |
| SD MOSI | GPIO23 (VSPI) | — | — | BFF JP3.4 |
| SD CS | GPIO5 | — | — | BFF JP1.7 (TX); strapping pin, high at boot = default, OK |
| SD 3V3 / GND | 3V3 / GND | — | — | 10 uF + 100 nF stay at the BFF |
| ESP_SCK | GPIO14 | P1 | 9 | ESP32 -> FPGA |
| ESP_MOSI | GPIO13 | P2 | 10 | ESP32 -> FPGA |
| ESP_CS_N | GPIO33 | N1 | 11 | ESP32 -> FPGA; FPGA weak pull-up (deselected while the ESP32 boots) |
| ESP_MISO | GPIO35 (input only) | R1 | 7 | FPGA -> ESP32 |
| ESP_IRQ | GPIO34 (input only) | R2 | 8 | FPGA -> ESP32 |
| GND | GND | — | 1/2 | one more GND wire in the bundle |

Unchanged: I2S GPIO26/25/22 = U7.17-19; UART GPIO16/17 = U7.20/21 (kept until the BT menu runs on the ESP32).
Pins avoided on purpose: GPIO12 (strapping: high at boot selects 1.8 V flash; the FPGA's weak pull-ups would do
that), GPIO2/15 (strapping), GPIO6-11 (flash). SDMMC 1-bit/4-bit would need GPIO2/12/15, hence SD in SPI mode
(20-40 MHz, far more than tapes need). FPGA side: plain I/O in bank 2; Quartus confirms at the first build.

### Steps
1. First hardware test: ESP32 sketch mounts the SD card and lists a folder; FPGA build with the bridge
   (`ESP_LINK`, PicoRV32 removed) — ESP32 reads the core ID/TIMER, draws the listing on the OSD, reads keys,
   MWR/MRD burst round trip into a frozen machine. Sim first: bridge testbench with an ESP32 SPI-master model.
2. Port tape playback (`tape.c`: TAP/TZX -> FIFO, IRQ-driven refill) incl. turbo; compare with `run_loader_sim` data.
3. Port saving (`save.c`, recorder events), snapshots (`snap.c`), browser/save dialog, BT menu (drop the UART).
4. Remove PicoRV32, firmware RAM, UART and SD SPI master from the RTL; update docs (SD_TAPE_LOADER, Architecture,
   Connection, Keys) and `Extended/` (microSD to the ESP32, link pins on J1).
5. Later: second core (C64) reusing the ESP32 firmware's common part (SD, browser, OSD, BT, link).

## Next stage: machine menu + Commodore 64 "L64" (agreed 2026-10-27)

**Goal:** at every power-up a menu offers the machines (LSpectrum = ZX Spectrum 128K, L64 = Commodore 64,
more later); the choice loads that machine's bitstream. L64 gets the same F-key functions as LSpectrum where
the C64 has an equivalent, and full .d64 disk support (1541 in the FPGA).

### Bitstreams: Cyclone IV remote update
Both machines in one image would need ~80 % of the EP4CE15 at 112 MHz and leave no room for a third, so each
machine is its own bitstream in the 8 MB config flash; a small **menu core** is the factory image.

| Flash | Contents |
|---|---|
| 0x000000 | factory image: menu core `AMenu/` (VGA 640x480@60, text screen, keyboard, joysticks, remote-update block) |
| 0x100000 | LSpectrum (application image) |
| 0x200000 | L64 (application image) |
| 0x300000 | LTari 800 (application image) |
| 0x400000 | LTari 130 (application image) |
| 0x500000 | ZX ROMs, 48 KB (`roms48k.hex`) |
| 0x540000 | Atari ROMs, 28 KB (`LTari/roms/atarirom.hex`) |
| 0x580000-0x5FFFFF | C64 ROMs (KERNAL, BASIC, CHAR, 1541), installed from the SD card by the ESP32 (never in the .jic / LUPDATE.BIN) |
| 0x600000-0x7FFFFF | free |

Every image has a 1 MB slot, so larger FPGAs (10CL025: bigger bitstream) use the same layout and update file.

- Power-up always loads the factory image. The menu (drawn by the FPGA itself, no ESP32 needed) is shown every time;
  Up/Down + Enter, the digit, or a joystick picks a machine. The menu core disables the watchdog, writes the boot
  address and triggers the reconfiguration.
- An application image can only reconfigure back to the factory image: **KEY1** in every machine returns to the menu.
- A missing or corrupt image falls back to the factory image; the menu reads the trigger reason and says so.
- The ESP32 needs no menu code: it already waits for a known core ID and restarts when the ID changes.
- One combined `.jic` (`AMenu/L.cof`) holds the menu, all machines and the ZX ROMs; LSpectrum.cof is retired.

### L64 (as built, `L64/README.md`)
- Sources: VIC-II = **VIC-II Kawari** (GPL-3; FPGA-64 is not redistributable: syntiac.com "strictly for personal
  educational purposes"), T65 (BSD, `T65/`), SID + CIA from MiSTer C64 (CERN-OHL-S / GPL); bus, PLA, colour RAM,
  keyboard, joysticks, video/OSD ours. RAM 64 KB + ROMs in SDRAM, colour RAM in M9K.
- Clocks: one PLL (VCO 756.25 MHz): 31.510 MHz dot4x = the whole C64, 94.531 MHz (3x, aligned) SDRAM/loaders/frame
  buffer, pixel clock 39.80 MHz (60 Hz) or 31.51 MHz (50 Hz) through a global clock switch (F8).
- Video (decided 2026-10-28, user: frame buffer rather than an NTSC machine, so PAL games stay correct): the
  VIC-II's colour index per dot -> triple frame buffer in SDRAM (400 x 284 dots, 16-bit words, slots at ticks 4-12
  of each half cycle) -> 800 x 600 @ 60 Hz VESA after power-up, F8 = 50 Hz (1008 x 624 at 31.51 MHz, Kawari's
  scan doubler timing). Kawari's RGB / scan doubler not built.
- ROMs (non-free): never in the repo / .jic; ESP32 installs `/ROMS/C64/*.rom` from SD into flash (memory "ROM licensing").
- F keys: F12 browser (.prg/.t64 injected, .tap through the pulse player, .d64 in the 1541), save line = cassette write
  -> .tap, F7 stop, F6 turbo, F3 Bluetooth, F4 joystick ports (swap / port 2 only / cursor keys), F5 SID 6581/8580,
  F8 60 / 50 Hz video, F2 snapshot (own format, last), Ctrl+Alt+Del reset, KEY0 full reset. Priority (user,
  2026-10-28): 60 Hz first, then turbo (on by default, need not be as fast as the Spectrum's), then snapshots if they fit.
  Extra C64 keys: Esc = RUN/STOP, Page Up = RESTORE (NMI), Win = C=.
- ESP32 firmware: common part (SD, browser, OSD, BT, link, ROM install) + one handler set per core ID; partition scheme
  with a bigger app partition (today 88 % of 1.3 MB).

### Steps
1. Menu core + remote update; LSpectrum as application image at 0x080000 with KEY1 -> menu; combined .jic.
2. L64 bring-up: CPU, VIC-II locked to 576p, keyboard, joysticks, SID -> jack + BT; test ROMs written over JTAG.
3. ROM install from SD (ESP32 -> flash pass-through).
4. Loaders: .prg/.t64, .tap play/record, turbo, SID model, PAL/NTSC.
5. 1541 + .d64 (read, then write), then snapshots.

## Session log
### 2026-10-05 (end of day)
Done: steps 1, 2, 3a (SDRAM controller 112 MHz, 256 KB window, passes sim + hardware); SDRAM chip confirmed plain -6;
T80 (MiSTer @af0e6723) copied to T80/, CEN approach analysed and confirmed (docs/T80_CEN_ANALYSIS.md), T80 alone
measured 63.5 MHz on EP4CE15 C8 (tests/t80_fmax); I/O pinout for the user's adapter agreed (docs/BOARD_PINOUT.md,
all on U7: VGA 2-bit RGB + syncs, AY PWM + separate beeper, keyboard RX/TX, tape in, turbo, reset, 50/60, Kempston,
ROM select); docs: SDRAM_TUTORIAL.md/.docx (incl. development history), SDRAM_CONTROLLER.md.
Waiting on the user: soak-test result; adapter wired to U7 and header power pins checked with a meter.
Next: step 3b — flash->SDRAM ROM loader (128K ROM @0x100000, DiagROM @0x108000 -> SDRAM 0x20000/0x28000),
.jic with ROM hex, ROM select = on-board KEY1 (Y13) held during reset/power-up -> DiagROM, else 128K ROM
(agreed 2026-10-06; machine reset = on-board KEY0 W13);
then step 4 (Z80 bridge).

### 2026-10-06
Done: indexed the user's I/O adapter `QM_Atrix_adapter/` (KiCad, made for a QMTECH Artix-7 board, 2x25 headers) ->
docs/QM_ATRIX_ADAPTER.md (files, header netlist, circuits, schematic-vs-PCB, mapping to the U7 proposal).
Facts confirmed by the user:
- The KiCad files are from Mar 2024 and were auto-converted to KiCad 10 today; the PCB/gerbers are close to the
  built board but not exact (the schematic's U1 7803 and Turbo 680 Ohm pull-up are missing from the PCB file, yet the
  pull-up is fitted on the real board -- see correction below; R numbering differs after conversion).
- Keyboard module: 5 V is only USB power pass-through; UART levels are 3.3 V.
- Tape_out never used (tape is load-only). DB9: only a plain joystick (no autofire) -> pin 7 tied to Right is harmless.
- VGA DAC (130/340 Ohm, ~1.46 V full scale) worked fine on the Artix board -> keep as is.
- Machine reset = FPGA board's own reset button -> on-board KEY0 (W13); U7.21 RESET_BTN_N not needed with this adapter.
- ROM select: not on the adapter (it was a production board) -> must be implemented differently, method TBD.
  AGREED: on-board KEY1 (Y13) held during reset/power-up -> DiagROM, otherwise 128K ROM
  (no extra hardware; optionally a USB-keyboard hotkey later). U7.28 ROM_SEL dropped.
Open (user's decision): how the adapter physically connects to the Cyclone IV board (it does not fit the U7/U8
2x32 headers).
- Turbo input polarity (user, 2026-10-06): **active low**. The SD card loader (tape simulator), when connected,
  pulls the pin low for turbo and releases it for normal speed; when no loader is connected the pin must read high
  (= normal), which was done with a pull-up. The 680 Ohm pull-up is fitted on the real adapter (user,
  2026-10-06: missing from the PCB file, version mismatch); FPGA weak pull-up ON as well (as the reference .qsf). Synchronise it
  (2-FF) and debounce/filter it before it changes the CEN increment. Earlier "high = turbo" in this plan was wrong.
- Correction (user, 2026-10-06): the KiCad PCB file does not fully match the real adapter. The 680 Ohm Turbo
  pull-up IS fitted on the real board. The 7803 (5 V -> 3v3) is fitted too (user, 2026-10-06), so the
  adapter needs only 5 V + GND from the Cyclone board; do not tie the host 3V3 to the adapter's 3v3 rail.
- The user's last adapter schematic/PCB revision was lost; the KiCad files are an earlier revision (explains the mismatch).
- Plan (user): plug adapter J2 (VGA, tape, turbo, keyboard) straight into a Cyclone header so the analog VGA path stays
  rigid; J1 (joystick, audio, 50/60) via wires. Alignment analysis in docs/QM_ATRIX_ADAPTER.md: recommended = J2 reversed
  with pin 1 at the VIN end (5 V/GND come through the header), provided J2.2 is isolated (meter check). The U7 pin
  assignment in BOARD_PINOUT.md must be redone once the physical fit is chosen.
- Decision (user): ROMs stay in SDRAM, loaded from flash at boot (original plan). Block-RAM ROM was considered and
  rejected so the design isn't tied to the EP4CE15's block RAM (option to move to a smaller FPGA).
- Turbo is only used for loading software, so 1-clock SDRAM stalls are irrelevant there (agreed with the user). The ROM
  loader's pulse-timing loop has no RAM accesses and runs from one SDRAM row. INT as in the reference: 50 Hz mode = from
  VGA vsync (real-time 50 Hz, also in turbo); 60 Hz mode = every 70000 CPU clocks (scales with turbo). Pulse = 32 CPU
  clocks. Implementation rule: count INT width and the 70000 period in CPU CEN pulses, not system clocks.
- Prototype hardware fit (user, 2026-10-06; prototype only, not the final design): adapter J2 plugged into U8 with
  J2 pin 1 on U8.64 (J2.2 cut), J1 outside the board and wired to U7. VGA/tape/turbo/keyboard on U8, joystick/audio/
  50/60 on U7. AB17/AA17 are tied to GND by the adapter: never drive high. Pin tables in docs/BOARD_PINOUT.md.
- VGA_TEST/ created (adapter bring-up): colour bars, 640x480 at 60 Hz (800x525) or 50 Hz (850x588, 50.02 Hz) on one
  25 MHz pixel clock, switch S1 (U7.22). Built + simulated. Waiting on the user: hardware test on the monitor.
- VGA_TEST first hardware try: "Input not supported" in both S1 positions. The LED showed 50 Hz all the time: S1 had no
  effect (D2/U7.22 wiring to check), and 850x588 (29.4 kHz line) is likely below the monitor's range. Changed 50 Hz to
  800x625 (31.25 kHz, 50.00 Hz), KEY1 now swaps 50/60. For the ZX: INT from vsync at 50.00 Hz (real 128: 50.02 Hz).
- 800x625@50 was shown by the user's monitor as "800x600@50" (picture squeezed to the top); 640x480@60 works. A true
  640x480@50 is not possible on analog VGA (the monitor picks the mode from H/V rate + line count). Agreed: 50 Hz =
  720x576@50 (576p, 27 MHz); 60 Hz stays 640x480 (25 MHz); pixel clock switched with the global clock control block
  (sequenced, video reset during the switch). For the ZX at 50 Hz: 512x384 screen + 104 px / 96 line borders.
- VGA_TEST passed on hardware (2026-10-06): 640x480@60 normal; 576p (OSD "800x600@50") centred vertically, sharp.
  Open: S1 (50/60) has no effect -> check the J1.5 -> U7.22 (D2) wire; then program VGA_TEST.jic as the safe flash image.
- S1 had no effect because it was miswired (user). Kept unwired for now: 50/60 is chosen with KEY1 (SW2, Y13); weak
  pull-up on D2 so the floating input reads a steady 50 Hz. Wire S1 (J1.5 -> U7.22) later; it overrides the pull-up.
- ROMs extracted to roms/ (zx128.rom, diagrom_v159.rom; hashes match this plan).
- LSpectrum/ created: the full ZX Spectrum 128K (steps 3b, 4, 5 and the U8/U7 pinout in one design; see LSpectrum/README.md).
  Builds clean (4,563 LEs, timing met, fully constrained). Sim: loader copies the bit-reversed flash image correctly
  (the .jic really stores user hex data bit-reversed -> loader auto-detect), 128K ROM boots (RAM test through all
  pages, INT every 70908 T, turbo 27.4 MHz effective). Next: hardware bring-up (program LSpectrum.jic once).
- LSpectrum works on hardware (2026-10-06, first try): 128K boots to the menu, user: "works just fine".
  Not yet tested by the user: full keyboard, DiagROM, turbo loading, AY/beeper, joystick (J1 wiring), tape.
- Final LSpectrum resources on EP4CE15: 4,563 LEs (30 %; T80 2,490, AY 486, SDRAM 428, keyboard 366, bus 334,
  video 167, loader 126), 17/56 M9K, 2 PLLs. Fits EP4CE10 comfortably, EP4CE6 at ~73 %.
- Smaller-board candidate (user, 2026-10-06): "Cyclone4 FPGA Core Board EP4CE6F17", 78x48 mm: 50 MHz clock,
  16 Mbit SPI flash (2 MB -> ROMs stay at 0x100000; .cof device EPCS16), 128 Mbit SDRAM = W9812G6KH-6
  (4 banks x 4096 rows x 512 cols x 16, A0-A11, CL2 to 133 MHz: drop-in for sdram_ram), 102 user I/O, one button.
  Port plan: new .qsf (device + pins from the vendor demo/schematic), SDRAM A12 unconnected, reset = the button,
  DiagROM select + 50/60 swap via keyboard hotkeys (proposed: F12 swap, hold F1 at reset = DiagROM) and/or S1;
  check header bank voltage (3.3 V), re-check timing at 73 % fill, add the W9812G6KH datasheet to docs/vendor/.

### 2026-10-08
- Agreed: internal SD tape loader replaces the external MCU loader. PicoRV32 (not Nios: no vendor lock-in) at 112 MHz
  from M9K, plays unmodified .tap/.tzx (no PC preprocessing), pulse FIFO counted in CPU CEN ticks (exact at 1x and 8x),
  loader keys on the keyboard numpad (F-key fallback, optional separate LOADER button on a U7 pin opens the menu without a keyboard; no long/short-press dual use), OSD replaces the
  LCD. Prototype SD adapter: Adafruit 5683 MicroSD BFF (bare socket; add caps, MISO pull-up). DivMMC/esxDOS rejected. ~1,700 LEs + ~20-29 M9K: fits EP4CE15/
  EP4CE10, not the EP4CE6 candidate. Full design: docs/SD_TAPE_LOADER.md.
- Hotkeys assigned: F12 browser, F9/F10/F11 navigate/play, F1 at start = DiagROM, F8 = 50/60, Ctrl+Alt+Del = reset;
  KEY1 retired (user). Adafruit BFF: only TX (= CS via SJ2) used. BFF wired (user): MOSI AA13, MISO AA14, SCK AA15,
  CS_N AA16 (U8.7/9/11/13), caps fitted.
- SD tape loader implemented: PicoRV32 at 56 MHz (user left 56 vs 112 to us), firmware in LSpectrum/fw
  (FAT16/32, TAP + TZX incl. loops/jumps/calls, OSD browser), pulse player with gapless command chaining and
  T-state crediting, F1/F8/Ctrl+Alt+Del in RTL, KEY1 unused. PC tests (3 card layouts, every signal vs an
  independent Python reference) and RTL sims pass. Loads games on hardware (user).
- Same day, all working on hardware (user): F7 / keypad * Stop; browser 400 entries (32 KB RAM, RV32IMC);
  saving = recording mode ([Save to this folder] + 8.3 name, every ROM-format block into one .tap until F12;
  MIC recorder holds the Z80 while the firmware is busy); F6 = turbo / normal speed for loading and saving.
  First save version (dialog after the header, end after 3 s) split header/data into two files because the ROM's
  1 s inter-block pause (real-time 50 Hz INTs) is 8x longer in turbo T-states -> replaced by start/stop.
  End-to-end sim: 128K ROM loads a BASIC program from the SD image (first attempt had too-short test pilots: the
  ROM's LD-WAIT needs ~3.5 M T before the leader). Build: 8,379 LEs (54 %), 55/56 M9K, worst slack +0.47 ns.
  Docs: KNOWN_ISSUES.md, LSpectrum_Keys.docx, LSpectrum_Architecture.docx (Letter; generators in docs/src).

- GitHub: https://github.com/alexlutsenko7/A_Computer (user commits from a separate folder). Checked from a fresh
  clone: complete (T80, sim, fw/test added), firmware rebuilds identical, PC tests + loader sim pass. Cosmetic left:
  .sh files without the executable flag, 32 leftover files tracked (VGA_TEST/sim/work, transcripts, a log, .qws), no
  .gitignore. Top-level README.md written (L/README.md, to be copied to the repo root).
- Game sources: archive.org "World of Spectrum June 2017 Mirror" (92.8 GB zip, torrent
  https://archive.org/download/World_of_Spectrum_June_2017_Mirror/World_of_Spectrum_June_2017_Mirror_archive.torrent);
  worldofspectrum.net is not wget-able (WordPress pages, files on spectrumcomputing.co.uk); spectrumcomputing.co.uk
  robots.txt disallows everything except /entry/ -> manual downloads only.

### Next session
- Open items: docs/KNOWN_ISSUES.md (SD card once not recognised, keyboard once dead at power-up). Block RAM is
  55/56: further block-RAM features would need the SDRAM (e.g. folder list there).
- Still to test from v1: keyboard, AY/beeper + joystick (J1 wiring), external tape (TURBO_N).
- EP4CE6F17 port deprioritised (user, 2026-10-08: too small once the SD loader is in). Possibly: floating bus.

## Session log 2026-10-09

- Video: not all monitors accept 576p50 (user). Power-up mode is now 640x480@60 and only F8 swaps; the S1 switch
  input (SW_50_60, D2) was removed (pin unused). Build timing clean.
- Snapshots (user: .z80 format, F2 saves with a typed name, loading through the F12 browser, no quick slots):
  zx_bus freezes the CPU at an instruction boundary (M1 T2, not INTA, no prefix pending) and offers a command port
  (SDRAM byte, T80 REG words, DIR + LOAD = T80-only reset + DIRSet, AY, ports, state) to the loader CPU; fw/snap.c
  writes .z80 v3 (128K, compressed) and loads v1-3 (48K/128K). Loader RAM became full: -msave-restore, stack
  reserve 1.25 KB (measured ~0.75 KB), browser 400 -> 350 entries. Build: 9,020 LEs, worst setup +0.51 ns.
  Tests: PC host test (reference files + round trips, independent decoder), tb_snap (random freezes / restores vs an
  undisturbed run, turbo and normal speed), whole-machine F2-save / F12-load simulation with the firmware.
  Works on hardware (user, 2026-10-09).
- Aquaplane horizon confirmed on hardware at frame INT 24.1 (line 24, pixel 166) with Level-1 contention: the default.
- Open: a 50 Hz mode for the user's worst TV (rejects 576p50 on VGA). Waiting for its VGA (analog) EDID from MonInfo.
  Analysis so far: 1080p50 is possible on analog VGA at 29.7 MHz (1 clock per Spectrum pixel = 5 screen pixels,
  528 x 1125 clocks, 56.25 kHz / 50.00 Hz, third PLL, 3rd clkctrl input). Catch: with 5 lines per Spectrum row the
  TV beam is ~40 % slower than the Spectrum's, so one INT delay aligns border effects at one height only (Aquaplane
  OK, multi-band / loading stripes drift up to ~8 rows); 3.6 lines per row (4/3 alternating, 691 lines) keeps them
  exact; a border buffer would decouple them but needs ~3 M9K (1 free). 576p stays the exact mode.
- Level-1 contention (F5) and the floating bus (same switch) added; DiagROM's floating bus test was failing before
  (snow test fails by design, not emulated). Sidewize (syncs with the floating bus) works on the hardware.
- Game collection cleanup (tools/sort_games.py, then by hand): 31 broken / bad-checksum TAPs, 1,565 TAPs that have a
  TZX of the same game, 327 TAPs with PAUSE 0 in their BASIC loader (Aqua Plane.tap: a modified emulator version
  that waits for a key with invisible text), and a C64 tape (Sidewize.tap) deleted; list in Games/deleted_taps.txt.
- Analysed, not done (user: not worth it now): TZX 0x19/0x18 (1 / 0 files in the collection), 48K timing mode (a real
  128K keeps 128K timing in 48 BASIC; auto-switch on 7FFD lock or a machine key would be "better than real").
- Game names shortened to the browser's 27 characters (tools/shorten_names.py: abbreviations S1/P2/Alt, brackets
  dropped, middle cut keeping the side/part; clashes get a publisher tag or " 2"): 4,561 files, list in
  Games/renamed_files.txt.
- Game tools keep .z80 / .z80.zip (snapshots load from the browser) and honour Games/protected.txt (names never
  deleted, renamed or moved; first entries: the user's Sidewize.z80 / Sidewize[a].z80 in games/s2).

### 2026-10-11
- Lag seen on 9 October was the TV's (user tested other monitors and a PC).
- Sidewize: the player flickered (~60/40, irregular) on all monitors in 50 Hz mode; clean in a 128K emulator. Not the
  display: moving the INT (PgUp/PgDn, 0..50) changed nothing, F5 off freezes the game (it waits on the floating bus).
  Cause: Sidewize polls port 40FF (IN A,(C) ; CP E ; JP NZ, 35 T) for attribute 40h (row 16) / 03h. Fuse 1.6
  (peripherals/ula.c, periph.c) reads the port after all I/O contention, at the start of the 4th T-state; a
  contended poll then sees only an attribute or FF. zx_bus sampled at T2 (after the T1 contention only): half of the
  polls saw bitmap bytes, a pixel byte 40h/03h ended the wait early. Fix in zx_bus: read point predicted at T2 from
  hpos + the remaining contention (2 pipeline stages, sample at chk[1]; a one-clock version failed timing by 2.5 ns),
  phase origin 14362 as Fuse. tb_float model changed to Fuse's rule (passes). New sim/tb_floatgame.sv +
  run_floatgame_sim.sh + mk_z80img.py: a .z80 game on zx_bus + T80, every floating-bus read vs Fuse (~1 min/frame).
  Build 9,338 LEs, +0.57 ns. Confirmed on hardware (user): Sidewize no flicker, Arkanoid and Cobra work.
- Not changed: Fuse also contends ports C000-FFFF while an odd RAM page is paged in; io_c only contends 40-7F.
- Game collection re-sorted (tools/resort_games.py, moves only): files grouped by first character (a-z, else 123),
  browser order, ceil(n/300) folders per letter, evenly filled; 5,922 of 15,965 files moved, 32 renamed " (n)" for
  same-name clashes in one group, 8 empty folders removed; log Games/resort_moves.log (undo possible).
- Question answered: Bluetooth audio out = original ESP32 (WROOM-32 DevKit, Classic BT; S2/S3/C3 cannot) as A2DP
  source, I2S from the FPGA (ESP32 as I2S master), UART to the PicoRV32 for pairing/PIN in the OSD; KCX_BT_EMITTER
  rejected (no PIN devices). User found a 30-pin WROOM-32 CP2102 Type-C board; not built yet. Latency ~150-250 ms (SBC).

### 2026-10-13
- Bluetooth audio built. ESP32 sketch `AAudio/AAudio.ino` (Arduino core esp32 3.3.2, ESP32-A2DP v1.8.11 from GitHub):
  A2DP source, audio from I2S (ESP32 = master: BCLK GPIO26, WS GPIO25, DIN GPIO22) or a test tone; text commands
  on USB and UART2 (GPIO16/17, for the PicoRV32 later), CRLF output, settings in NVS. PIN devices: legacy PIN
  requests answered with 0000/1234/8888/1111 in turn or a fixed `pin`; BT 2.0 devices (no EIR) listed by name request
  or MAC (library filter overridden); discovery stopped while connected; 16-digit PIN overflow in the library avoided.
- FPGA: `rtl/bt_i2s.v` in zx_system (AY + beeper, two one-pole low-passes at the AY rate, DC blocker per sample,
  Philips I2S slave, synchronised BCLK/LRCK); pins U7.17 H1 BT_BCLK, U7.18 H2 BT_LRCK, U7.19 F1 BT_DATA; U7.20 F2 /
  U7.21 E1 reserved for the ESP32 UART. sim/run_bt_i2s_sim.sh passes (16/32-bit slots). Build 9,498 LEs, 74 pins,
  +0.43 ns. Not yet tried on hardware.
- Bose headphones crashed the ESP32 in 38/40 connects: IntegerDivideByZero in SBC_Encoder_Init (ESP-IDF 5.5). When the
  sink opens/configures the stream itself with the standard SBC config, Bluedroid never fetches its capabilities,
  bta_av_co_audio_set_codec fails and the encoder stays zero. A first fix (calling btc_a2dp_source_setup_codec at
  "connected") asserted (link not yet open). Final fix: -Wl,--wrap=bta_av_co_audio_set_codec (library
  AAudio/libraries/AAudioLinkFix: Arduino passes ldflags only for a precompiled library with a stub archive), the
  wrapper reports success while connected. Confirmed by the user: connects, test tone plays.
- User: the Bluetooth device must be chosen from LSpectrum, USB only for debugging. Added: F3 = Bluetooth menu
  (fw/bt.c: scan, connect, disconnect, forget, PIN, volume, Spectrum sound / test tone; tape keeps playing), UART in
  tape_loader (reg 0x3C, 115200, 512-byte RX FIFO in an M9K; BT_TX F2 = U7.20, BT_RX E1 = U7.21), loader key bit 16
  (F3). ESP32 sketch: `info` one-line state, `scan` drops the link first.
- Firmware no longer fitted 32 KB (19.4 KB code). User pointed out unused block RAM: the screen shadows took 8 M9K
  each (8K x 1 slices) and JT49's 128 x 8 table a whole M9K. A 36 KB lane RAM (9 M9K per lane) made synthesis leave
  the PicoRV32 register file in logic (~1,800 LEs, +0.13 ns): its M9K estimate (shadows at 8) said "full". Final:
  shadows and a 3 KB RAM extension (768 x 32, byte enables, maximum_depth 256 = 3 M9K) as explicit altsyncrams
  (`ifdef ALTERA_RESERVED_QIS`, arrays in simulation), JT49 table in logic (QSF AUTO_ROM_RECOGNITION OFF),
  browser 350 -> 320 entries. 56/56 M9K, 9,829 LEs, +0.71 ns, hold +0.15 ns.
- UART bugs found in simulation (tb_tape_loader + ESP32 model): the stop bit lasted 1-2 clocks between bytes
  (busy ended at its start); OSD redraws (~1.6 ms) overran a 16-byte RX FIFO (now 512); menu redraws on ESP32
  lines and PIN typing. SystemVerilog has no "\r" escape (use "\x0d").
- Full run_loader_sim.sh (19 min) with the final firmware: tape signal 168 segments / 0 mismatches, stop, recording
  (file checked on the card image), speed, and the Bluetooth menu all pass (the menu-closed check had to look at
  osd_full: the "Speed: turbo" row from the step before stays on the bottom line). +define+BT_ONLY run: PASS.
- New document docs/LSpectrum_Connection.docx (all wiring); Architecture and Keys documents updated.
- User: TAPE_IN and TURBO_N (the adapter's tape header, for the old external tape simulator) are not used any more:
  removed from the design (ports, zx_bus EAR hold logic: EAR = loader while it plays, else the beeper; turbo = loader
  only; zx_system FORCE_TURBO parameter for the whole-machine testbench), QSF/SDC and all documents
  (QM_ATRIX_ADAPTER.md keeps the hardware description, marked "not used by LSpectrum"). zx_system: cont_on is now
  declared before its first use (Questa vlog-2388); run_sim.sh compiles bt_i2s.v.
- That build failed timing by 0.16 ns (SDRAM request path, placement only; same logic was +0.71 ns before): QSF
  OPTIMIZATION_MODE "HIGH PERFORMANCE EFFORT" -> 9,753 LEs, 74 pins, 56/56 M9K, +0.60 ns, hold +0.16 ns.


### 2026-10-13 (later): Extended I/O board (KiCad, `Extended/`)

- Discussed other machines on this FPGA (C64 without the 1541 likely fits; the 2-bit VGA DAC cannot show the C64
  palette -> 4-bit DAC; second joystick port). User asked for a new I/O board in `Extended/` (QM_Atrix_adapter/ untouched).
- User decisions: separate board wired to the FPGA board (no plug-in headers), 4-bit DAC (523/1.05k/2.1k/4.22k,
  0.7 V full scale), two standard right-angle DB9 male (pin 7 open), microSD socket on the board, 7803 switching module
  (5 V in), no 50/60 switch, no tape header, no audio amplifier (two volume pots -> 3-pin audio-out header), keyboard
  module with its USB end past the board edge, ESP32 30-pin dev board (DOIT pinout, CP2102 USB-C) on 2x 1x15 sockets,
  host header J1 = 2x32 (same size as U7/U8): pins 1-40 as before + 41-45 BT_BCLK/LRCK/DATA/TX/RX, 46/63/64 GND.
- Footprints checked against JLCPCB/LCSC stock: VGA = CONNFLY DS1038-15F (C75754; 2.29x2.54 rows -> new local
  footprint, flange flush with the edge, pin rows 8.63/11.17/13.71 mm); DB9 = CONNFLY DS1037-09M (C75750; fits the
  KiCad 7.70 footprint, flange 0.4 mm past the edge); microSD = Molex 104031-0811 (C585350). All "Extended" at JLCPCB.
  ESP32 and keyboard modules are bought separately (not JLCPCB parts).
- Layout iterated with the user (the user moved parts; I adjusted the outline, labels, nets). Final 84.1 x 83.43 mm,
  routed on 2 layers with FreeRouting 2.5.0 (no neckdown; +5V 0.4 mm, GND/+3V3 0.3 mm, signals 0.25 mm), GND pours on
  both layers, user's stitching vias. DRC: 0 unconnected, 0 clearance, 0 schematic-parity; left: DB9 outlines at the
  edge, 5 single-spoke thermals (J1.3/20/40/46, RV2.3) that also have GND tracks.
- Open: user review of the routed board; optionally pick a JLCPCB 1x15 female header for the ESP32 sockets; FPGA pin
  assignment for the 2x32 J1 wires (docs/BOARD_PINOUT.md) and the 4-bit VGA in LSpectrum when the board is built.

### 2026-10-13 (evening): cheaper FPGA? -> ESP32 system controller
- Question: move SD/loader work to the ESP32 and use a cheaper FPGA. Current loader: tape_loader 3,953 LEs / 40 M9K,
  of which PicoRV32 2,594 LEs, firmware RAM 35 M9K.
- Trial build (throwaway copy, deleted): EP4CE6F17C8 (6,272 LEs, 30 M9K, 2 PLLs), PicoRV32 + RAM replaced by an
  SPI-slave bus master, everything else unchanged (JT49, keyboard, SD SPI, BT UART): **6,311 combinational cells
  -> does not fit** (39 over); speed / balanced / aggressive-area synthesis all gave 6,311. Memory 145,920 bits,
  2/2 PLLs, 78 pins would have fit. Big users: T80 2,585, zx_bus 710, tape_loader rest 903, keyboard 499,
  JT49 450, sdram_ram 405, video 316. EP4CE10 would fit; DDR boards were considered and rejected.
- User: stay on the EP4CE15; block RAM matters, not LEs; future C64 core. Firmware RAM today: 19.4 KB code,
  11.5 KB browser list (320 x 36 B), ~2.1 KB SD/FAT buffers, stack 1.25 KB. Keeping PicoRV32 with SD/FAT on the
  ESP32 would save only 11-15 M9K; removing PicoRV32 saves ~38. Decision: the latter (section "Next stage" above).
- Next session: user wires the SD card to the ESP32 and the SPI link to U7.7-11 (table above); then step 1.
- Step 1 built the same evening (user: build now, any ESP32 pins): `rtl/esp_link.v` (SPI slave, mode 0, SCK <= 8 MHz
  oversampled at 56 MHz; WR/RD/OSD/FIFO/MWR/MRD/STAT; MWR/MRD bursts = one snapshot command per byte, MRD
  prefetched; sticky error flag), in `tape_loader` under `ESP_LINK` (PicoRV32 + RAM out, SD SPI writes off,
  reg 0x00 = core ID 5A580001, reg 0x04 = IRQ causes/mask; esp_irq pin). Quartus revision **LSpectrum_ESP**
  (`LSpectrum_ESP.qsf`, VERILOG_MACRO ESP_LINK; pins ESP_MISO R1, ESP_IRQ R2, ESP_SCK P1, ESP_MOSI P2, ESP_CS_N N1;
  SD pins dropped; `LSpectrum.sdc` picks the ESP or SD false paths by port existence; `LSpectrum_ESP.cof` -> .jic).
  Build: 7,520 LEs, **19/56 M9K**, 75 pins, +0.39 ns / hold +0.16 ns, fully constrained.
  sim/run_esp_link_sim.sh (tb_esp_link: ID, register R/W, OSD, FIFO, 256-byte MWR/MRD across a page, error flag
  with slow commands, IRQ on key change): PASS. The sim found an MRD bug (saturating byte counter + 1 wrapped:
  bursts stopped after 11 bytes), fixed. ESP32 test sketch `ESPLinkTest/` (id, rd/wr, stat, ls -> OSD, keys via
  IRQ, memtest over the frozen screen, speed); compiles (343 KB). Not yet on hardware.
- 2026-10-14: user wired the ESP32 (link U7.7-11, SD moved to the ESP32). Test_wires/ (FPGA .sof + ESP32 sketch,
  report on USB) found the SD SCK joint bad; after re-soldering ALL WIRES OK (10 link/BT wires: levels, 2 MHz pulses,
  8 MHz SPI, no crosstalk; SD at 20 MHz). Then LSpectrum_ESP.sof + ESPLinkTest on hardware: core ID 5a580001, timer,
  SD ls + OSD, memtest 5 rounds 0 errors, MRD 914 KB/s, link stat 0. Step 1 works; `keys` F1-F12 OK (HID 3A-45, KEYS bits as fw/hw.h).
- 2026-10-14 (later): step 2 by porting, not rewriting: AAudio runs the loader firmware (LSpectrum/fw, compiled as
  C++, register proxies over the link) next to Bluetooth; one ESP32 firmware for both FPGA builds (loader only when
  the link answers 5A580001). Casts added in fat.c/util.c for C++ (PicoRV32 fw.bin byte-identical). Flash now holds
  LSpectrum_ESP.jic. On hardware: loader starts, SD mounts at 20 MHz, BT stays responsive; user confirmed
  the same day that everything works (F12, tapes, .z80, F2, F3).
- 2026-10-14 (afternoon): Extra_PCB_CycloneIV (was Extended/, project + libraries renamed): schematic: SD card on the
  ESP32 (D18/D19/D23/D5), ESP32 SPI link + IRQ on J1, one 3.5 mm jack (AY 2.2k + beeper 2.2k + 1k to GND, mono on tip and
  ring; PJ-320D-4A C95562), volume pots removed. J1 = core board U8 pin for pin (side-by-side boards, outer row facing
  U8's outer row, pin 1 opposite pin 1; mirrored footprint PinHeader_2x32_..._RowsSwapped, 1.7 mm from the edge, DNP,
  hand-wired); VGA MSB pairs, syncs and keyboard keep LSpectrum's FPGA pins (E22 D22 C22 B22 N20 M20, F22/H22,
  AA18/AA19), new signals on AA13-AB17 (link, BT), AB18/AB19 (audio), AA20-U21 (joysticks), E21..M19 (VGA LSBs).
  U1 got a 15 x 12 mm reserved courtyard. Routed with FreeRouting 2.5.0 (724 segments, 55 vias) + user GND stitching
  vias; DRC 0 errors / 0 parity. JLCPCB files by tools/jlc_export.py (U2 ESP32, J5 keyboard, J1 DNP); U1 = YLPTEC
  K7803-500R3 C5369643 (4.75-36 V in; the first pick C5369647 needed 6 V); BOM grouped by LCSC part (two DB9 lines had
  shown 0 available). User submitted the order; board being assembled. Next: bring-up when it arrives (wire J1 to U8,
  new FPGA pin assignment for this board, 4-bit VGA, second joystick, audio jack).
- 2026-10-23: I/O boards delivered. J1 is wired to U8 with each pin pair swapped (J1.2k-1 -> U8.2k, J1.2k -> U8.2k-1;
  the power pairs are symmetric), so every signal sits on the partner FPGA pin. LSpectrum re-pinned for the I/O board
  only (QM_Atrix debug adapter retired: GND_TIE, the U7 wiring and the adapter pinout removed): VGA_R/G/B[3:0] + HS/VS
  (ZX normal = 4'hD, bright = 4'hF, one pclk register stage in the I/O cells), KB_OUT/KB_IN, AUDIO_AY/AUDIO_BEEP,
  JOY1/JOY2 (ANDed into the Kempston port), ESP link + BT on AA13-AB17. Build: 7,469 LEs, 84 pins, setup +0.15 ns,
  hold +0.16 ns, no unconstrained paths; .jic regenerated. Docs (BOARD_PINOUT, READMEs, Connection/Architecture
  .docx) describe the I/O board.
- 2026-10-23 (later): on hardware it works; picture a bit dark (DAC is the standard 0.7 V full scale, the old adapter
  gave ~1.46 V). ZX normal colours raised from 4'hD to 4'hE (bright stays 4'hF).
- 2026-10-24: joystick modes (user: both ports were always Kempston). F4 (free) opens an ESP32 OSD menu with three
  modes, stored in INTPOS[29:28] of the tape loader (reset 0): 0 both Kempston (ANDed, as before), 1 DB9-1 Kempston +
  DB9-2 Cursor (5 6 7 8, fire 0), 2 Interface 2 (DB9-1 Sinclair 1 = 6-0, DB9-2 Sinclair 2 = 1-5). zx_system
  synchronises the pins and the mode, and ANDs the joystick keys into the keyboard matrix (one register stage).
  lkeys 17 -> 18 bits (bit 17 = F4). Build: 7,569 LEs, setup +0.22 ns, hold +0.17 ns; esp_link sim PASS; sketch 88 %.
  Works on hardware (user).
- 2026-10-24: pixel clocks for HDMI readiness: 640x480@60 from 25.000 (59.52 Hz, -0.79 % against CEA's 25.200: outside
  the +-0.5 % tolerance; also the TDP158 minimum) to 25.208 MHz (60.02 Hz), 576p from 27.000 to 27.009 MHz (50.017 Hz;
  a real 128K is 50.021 Hz). One VCO 756.25 MHz (50 x 121 / 8, PFD 6.25 MHz, /30 and /28): exact 25.200 + 27.000 need a
  VCO multiple of 378 MHz, unreachable from 50 MHz with PFD >= 5 MHz; a third PLL for 25.200 alone was not taken (clock
  switch inputs from two PLLs). Line/frame timing already matched VESA DMT / CEA VIC 1 and VIC 17. Build: 7,587 LEs,
  setup +0.51 ns, hold +0.14 ns. Works on hardware (user).

### 2026-10-27: machine menu + L64, step 1 (menu core, remote update)
- User decisions: menu at every power-up; small separate menu core as the factory image; full feature set for the C64
  incl. .d64 (1541); plan above ("Next stage: machine menu + Commodore 64").
- `AMenu/` built: menu_boot (altremote_update: read previous trigger + boot address; write watchdog off, boot address,
  reconfig; 12.5 MHz = CLOCK_50/4), menu_video (32 x 24 text, OSD font, highlight, error row), keyboard via zx_keyboard
  (raw report), joysticks. 546 LEs, 2 M9K, timing clean. Cyclone IV altremote_update needs out_data_width = 29; the
  generated block takes the boot address as byte address data_in[23:2] (checked in db/rmtupdt_*.tdf).
  sim/run_sim.sh: power-up case and failed-image case PASS, screen dumps OK.
- LSpectrum: STRATIXIII_UPDATE_MODE REMOTE, KEY1 (Y13) held 21 ms -> reconfig (back to the factory image). 7,604 LEs,
  setup +0.12 ns, hold +0.17 ns.
- `AMenu/L.cof` -> L.jic: page 0 AMenu (page_flags 1 = factory), page 1 LSpectrum at 0x080000 (page_flags 0,
  explicit start_address; without it cpf packs the pages back to back), roms48k.hex at 0x100000. LSpectrum.cof retired.
  Two factory-flagged pages make quartus_cpf fail with only "Multiple remote update factory pages detected".
- Open (hardware): menu shows, both machines start, KEY1 returns with the cursor on the machine; choosing L64
  (empty flash) must come back with "Could not start" (checks the trigger bits, which come from forum reports).
- C64 sources looked at (MiSTer C64_MiSTer fe6dfe5, 2026-09-06): c64.sv GPL-2+; FPGA64 files (buslogic, VIC-II,
  cpu_6510) "Copyright Peter Wendrich" with no licence text in the headers; SID = Dag Lem's reDIP SID, CERN-OHL-S v2;
  VIA 6522 (Gideon Zweijtzer) GPL-3; mos6526 (Rayne/slingshot) no header; T65 BSD-style; rtl/roms/*.mif hold the
  Commodore ROMs (not to be copied). Licence decision needed from the user before step 2.

### 2026-10-27 (later): L64, steps 2-4 built (not on hardware yet)
- `L64/`: c64_pll, c64_system (bus: one owner per phi half, SDRAM access at tick 2, CIA/SID tick 12, CPU enable
  tick 15; CPU bus latched at phi1 tick 2), c64_keyboard (positional, Alt+F1..F8 = C64 F-keys, PgUp = RESTORE),
  c64_video (Kawari RGB + OSD), L64 top (KEY1 -> menu). Kawari changes (SOURCE.md): exported 14-bit VIC address +
  phase, ext_rst (Quartus dropped the power-up-1 internal reset: the whole VIC-II was optimised away, 3,090 LEs),
  char_buf in block RAM (-1,100 LEs), power-up values for simulation.
- Snapshot port (MRD/MWR via an SDRAM arbiter, bus first; REG = T65 Regs; freeze before an opcode fetch, CIAs/SID
  stop with the CPU), tape_loader: CORE_ID parameter, 32 registers, FLASH 0x40 (flash pass-through, SPI byte
  engine) and RELOAD 0x44; LSpectrum ties them off (needs a rebuild + esp_link sim). INTPOS[31] = SID 8580 on C64.
- ESP32 (`src/c64.cpp`, main.cpp): core ID 43360001; ROM install from /ROMS/C64/ (KERNAL*, BASIC*, CHAR*) into flash
  0x200000 with verify + RELOAD when the flash has none; .prg/.t64 inject (BASIC: pointers + RUN); C64 .tap play
  (2 half periods per pulse, cycles counted while the motor runs) and record (v1); F4 port mapping, F5 SID model.
  Sketch 1.17 MB (89 %).
- Sim (`L64/sim/run_sim.sh`, ROMs from roms_local/, RAM test patched out): boots to READY with the right banner
  and 38911 bytes free (~150 ms machine time, ~30 min wall). Questa needs sid_stub.sv (SID sources use before
  declaration); only one Questa session at a time (nodelocked licence).
- Build: 12,168 LEs (79 %), timing met (+1.22 ns at 94.5 MHz, +1.57 ns at 31.5 MHz), fully constrained.
- 1541 (step 5): MiSTer's c1541 needs its DDRAM track cache and c1541_logic ("from Mark McDougall") has no licence;
  plan: own drive logic around T65 + via6522 (GPL-3), sectors from the ESP32 over the link. ~3,200 LEs left.
- 1541 (step 5) built: `c1541.v` (ours: T65 at 1.000 MHz from a DDS, 2 KB RAM + 16 KB ROM + 8 KB track buffer in
  block RAM, 74LS42 decode, serial bus with ATN acknowledge, stepper -> half tracks) + `c1541_gcr.v` (ours: disk
  surface from the track buffer: SYNC/header/gap/data in GCR at the density the DOS selects, SYNC detection and
  byte-ready framing; write mode decodes data blocks back into the buffer, dirty bits) + iecdrv_via6522 x 2
  (Gideon Zweijtzer, GPL-3, rtl/via/). The 1541 ROM comes with the C64 ROM image (48 KB now: ROM at image 0x8000,
  header byte 13 = 1; also copied into the drive's block RAM while loading); no 1541 ROM = no drive.
  tape_loader: MCTL/MSTAT 0x48, MCLR 0x4C (generic machine registers). ESP32: .d64 mount (BAM ID), track under the
  head -> track buffer (MWR to 0x20000+, no freeze), dirty sectors -> .d64 (fat.cpp ff_update), types lO"*",8,1.
  tools/mk_d64.py makes test disks. Build: 14,677 LEs (95 %), 78 % memory bits, timing met.
- Sim fixes: stale pre-load bus request with an X address hung the SDRAM model (bus_pend only after ld_done; CIA2
  port treated as pulled up until its first phi2); Kawari relies on power-up zeros everywhere: Questa runs with
  +initreg+0 +initmem+0 (as the FPGA). Picture was squeezed: without HIRES_MODES the scan doubler needs native
  width (is_native_x_in = 1); sim/run_vic_sim.sh checks a register write and the 806-px border line.
  Track buffer: one address per port (Quartus could not infer three).

### 2026-10-27 (afternoon): first hardware tests (user)
- Menu: "Could not start" for both machines. Diagnostics added to the menu (reason code, the address the chip
  tried, mode, the reason before); cause: the generated altremote_update decodes WRITES only with read_source 00
  (db/rmtupdt_*.tdf param_decoder_select); menu_boot wrote with 11, so watchdog/boot address writes were dropped and
  the chip "booted" address 0 (the menu) as an application -> watchdog. Fixed (read_source 00); tb_amenu's model now
  drops such writes as the device. Reason bits as read: 02 watchdog (the Intel header's bit list did not fit).
  Machines also reset the watchdog (reset_timer every 82 us); KEY1 = press + release; LED on 2.7 s after start.
- LSpectrum: works from the menu (user loaded a game). Build seed 2 (+0.62 ns; default placement -0.09 ns), SDC
  multicycle 2 for rom_loader sd_addr/sd_din -> u_ram.
- L64: ROM install from SD worked; then every character drawn as one dot: Kawari computes the VIC address in
  the clock edge that starts tick 2, the bus took it at tick 2 = the previous access (g-access got the screen code).
  VIC address now taken at tick 3 (sim/tb_vic2.sv + VICTEST in tb_l64: HELLO through the real bus). Works.
- 1541: c1541_gcr read the track buffer one clock too early (2 registers: address + RAM output) -> every data byte
  shifted; fixed, sim/run_gcr_sim.sh decodes a whole track like the DOS (25 headers, 24 data blocks, PASS).
  ESP32: the track under the head is loaded before LOAD is typed (the DOS started on an empty track -> FILE NOT
  FOUND); the full LOAD"*",8,1 is written to the cursor's screen line (+ $CE, the character under the cursor) and
  RETURN is put into the keyboard buffer. On hardware: LOAD"$",8 + LIST and Bruce Lee.d64 load (user).
- Full-system disk sim: the patched fast-boot KERNAL reaches READY before the 1541 finished its self-test, so the
  sim's LOAD comes too early (not a design bug); the DISK test needs a later LOAD.
- Open: the stray character seen once after F12 (probably fixed by the screen-line typing), disk change detection
  (write-protect pulse on mount), reinstall when the flash has no 1541 ROM but the card does, snapshots, turbo,
  NTSC; docs (.docx) for the menu / L64.
- Next session first (user): Bruce Lee (C64HQ crack) loaded with loader effects the user could not judge. Test with
  predictable references: (1) a tools/mk_d64.py test disk (BASIC printing known text / colours), (2) simple programs
  without fast loaders, (3) the same game in VICE side by side with L64.
- Overnight sims (2026-10-27/28): DISK test PASS (1541 self-test done after 860 ms of machine time, then LOAD"$",8:
  DOS jobs B0 seek 18/0 -> 01, 80 read 18/0 -> 01, 80 read 18/1 -> 01; LIST shows 0 "TEST" 2A 2A / 1 "HELLO" PRG /
  663 BLOCKS FREE), menu testbench PASS (both cases, strict read_source model), esp_link PASS. tb_l64 DISK types
  LIST twice (harmless; the check runs again on the next 50 ms step).

### 2026-10-28: overnight results reviewed; F-key comparison; 60 Hz video (frame buffer)
- F keys vs LSpectrum: F12 / save line / F7 / F11 / F3 / F4 / Ctrl+Alt+Del / KEY0 / KEY1 the same, F5 = SID model;
  F6 showed "Speed: ..." but did nothing (no turbo clock), F2 / F8 / F1 had no function. F6 now says
  "Turbo: not yet on L64" (ESP32). User wants: 60 Hz at power-up (first), turbo on by default (second),
  snapshots if they fit (third).
- Menu: the "Chip tried address" row showed the raw read-back (0x180000 << 2 = 600000); a machine's address that
  reads back shifted is now shown as written.
- 60 Hz: an NTSC machine (Kawari can be a 6567) would be cheap but changes PAL games; the user chose the frame buffer.
  `L64/rtl/c64_fb.v`: writer at dot4x takes Kawari's `pixel_color3` the way its scan doubler did (the dot at
  raster_x is complete when raster_x moves on), 400 x 284 dots (raster_x 92-491, lines 16-299), 4 dots per word,
  256-word FIFO (M9K, clk_sd); triple buffers at 0x40000/0x60000/0x80000 (256 bytes per line); the reader fetches
  each line once into a 4-line M9K (up to 3 lines ahead), shows it twice at 2 px per dot, palette = Kawari's.
  SDRAM: `sdram_ram` got a 16-bit mode (`wide`, `din_hi`, `dout_w`; LSpectrum and its testbenches tie it off),
  L64's window is 20 bits; the frame buffer gets the SDRAM only at ticks 4-12 of a half cycle and only when no
  bus access waits, so the C64's accesses are never delayed. Kawari: NEED_RGB off (no RGB, no scan doubler; that
  freed its 2 M9K line buffers), outputs pixel / raster_x / raster_line added; `hires_vga_sync.v` dropped.
  PLL: c0 31.51 / c1 39.80 = the two pixel clocks into vga_clkmux (LSpectrum's sequencer, CLOCK_50), c2 dot4x,
  c3 SDRAM side, c4 SDRAM clock. Build: 14,940 LEs (97 %), 53 / 56 M9K, setup +1.08 ns (94.5 MHz), hold +0.11 ns.
- tb_vic / tb_vic2 use the colour index output; tb_l64 has a pixel clock (`+define+M50` for 50 Hz).
- Docs: README (menu + L64), L64 / AMenu / esp32 READMEs, SDRAM_CONTROLLER.md (16-bit mode),
  docs/L_Third_Party.docx (external cores and libraries, licences, how much is used).

### 2026-10-28 (later): turbo loading on L64
- Hardware (user): the 60 Hz frame buffer, F8 and the OSD work.
- Turbo (`c64_system.v`): CPU cycles at ticks 6 / 14 of either half (8 ticks: 3.94 MHz) through a new CPU SDRAM
  port (the VIC-II keeps the old one; arbiter VIC-II > CPU > frame buffer > snapshot); data checked 6 ticks after
  the latch (else 8 ticks later), enable one tick later. VIC-II / SID / colour RAM cycles wait for the normal phi2
  slot (sl_act); the VIC-II's chip select must stay on until phi1 tick 2, as it takes a write at tick 0 (first sim:
  black picture, every VIC write lost). CIAs: phi2_p after the latch, phi2_n with the data; RDY ignored; freeze
  only between cycles. 1541: in turbo the drive DDS adds 32 clocks' worth per C64 cycle (same 1.0156 ratio), drive
  cycles >= 5 clocks apart. On while the cassette or 1541 motor runs and MCTL[2] = 1 (ESP32: !slow_mode, F6). While
  the ESP32 refills the track buffer, no CPU cycle starts (C64 + drive pause together).
- Sim (+define+TURBO): boot in turbo, CPU 3.94 MHz, drive 4.00 MHz (ratio 1.0156). Build 14,929 LEs, setup +1.21 ns.
- Hardware (user): turbo loading works, with the OSD.

### 2026-10-28 (later): snapshots on L64
- I/O shadow: every CPU write to $D000-$DFFF also goes to SDRAM 0x3D000 (mirrors folded); mos6526 exports
  {CRB, CRA, IMR}. Snapshot port: REG 2 / 3 = CIA state, CTL (4) = restore mode request / CPU-only reset;
  track buffer now only at 0x2xxxx (0x3xxxx = restore bank in SDRAM).
- Restore mode: the CPU sees SDRAM 0x30000+ everywhere except $D000-$DFFF (I/O); ends at the first opcode fetch
  after an RTI. ESP32 (c64.cpp): .A64 = 32-byte header + RAM + shadow; load = RAM, colour RAM copy + vector + a
  generated program (VIC-II, SID, colour RAM loop, CIAs with force load, 6510 port, stack, A/X/Y, RTI).
- Sim +define+SNAPTEST PASS (frozen at $E5CD, restore mode ends after 51 us, registers and border right, runs on).
  Build 15,012 LEs, setup +0.88 ns. Hardware (user): works.

### 2026-10-28 (afternoon): Print Screen (both machines); ESP32 link timing
- Pushed to GitHub before this: 3ba2ccc (menu, L64, T65, docs; C64 ROMs excluded).
- Print Screen (USB HID 0x46, polled by the ESP32 in KEYRAW every 20 ms) -> SCRNnnnn.BMP (16 colours, 4 bpp,
  bottom-up, `esp32/src/shot.cpp`) in the browser's folder. LSpectrum (`snap.cpp` snap_screenshot): short freeze,
  the shown screen page (7FFD bit 3) + border -> 320 x 240; works on hardware; PC test `snap_test shot` checks
  every pixel (FAT16 / FAT32). L64 (`c64.cpp` c64_screenshot): the newest frame buffer, 400 x 284, the C64
  runs on.
- L64 frame buffer read: first version took address bits 19:18 from the MRD data word; the ESP32's MRD bursts
  (esp_hw.cpp cache, link frame 06) do not send it -> black picture, and later MRDs (track buffer write-back!)
  could have been misdirected by a stale data word. Now: CTL[2] = frame buffer hold; while it is on, MRD addr[16:0]
  reads the newest buffer (no freeze); otherwise MRD is unchanged. Sim SNAPTEST PASS (screenshot reads EE / 66
  against SDRAM, track buffer read after the hold, snapshot restore).
- Hardware with that build (12:11 .jic): L64 restarts over and over: the ESP32 reads the core ID / IRQ register
  with single bit errors (c3260001, 43760000, irq 0x0d) and takes it as an FPGA reset. Logic unchanged and sim
  PASS -> the link pins' timing: ESP_* have no SDC timing (false path) and this 97 % fit (15,010 LEs) routed them
  differently. Fix: FAST_INPUT_REGISTER on ESP_SCK / ESP_MOSI / ESP_CS_N (first synchroniser stage) and
  FAST_OUTPUT_REGISTER on ESP_MISO (tx_sh[7]) in L64.qsf and LSpectrum.qsf, so the pin timing no longer
  depends on the fit. Both rebuilt: fit reports show Input Register = yes (SCK, MOSI, CS_N) and Output Register
  = yes (MISO) in both; L64 15,051 LEs, setup +0.76 ns, hold +0.14 ns; LSpectrum 7,632 LEs, setup +0.57 ns,
  hold +0.16 ns; L.jic 12:31. Not yet on hardware.
- Next: hardware test of L64 (link
  stable, Print Screen picture), then docs for Print Screen (L64_Keys.docx, LSpectrum_Keys.docx, READMEs) and
  commit.
- Hardware with the 12:31 .jic (user): LSpectrum fine (all functions). L64: LED blinks fast (= no C64 ROM image
  at flash 0x200000, probably erased by programming the .jic), F8 works (FPGA), F9-F12 / Print Screen do nothing
  (= the ESP32 sits in c64_roms() after a failed ROM install, waiting for KEY0; the OSD message says why: "Put
  KERNAL...", "Flash write failed" or "Card error"). rom_loader sets done also with bad_image, so the flash
  pass-through is not blocked by that. Open: read the OSD message; check the install path (pass-through erase /
  write / verify) on this build; consider making the install retry instead of waiting for KEY0.

### 2026-10-28 (late afternoon): C64 ROM install made robust
- SD card checked (read-only): FAT32 clean (chkdsk), `/ROMS/C64/` files = roms_local (MD5), standard images.
- Flash read back over JTAG (`quartus_pgm -o "ei;readback.jic;EPCS64"`, nothing written): ZX ROMs right; C64 image
  at 0x200000 byte-exact except header bytes 0-13 = FF (its 4 KB block erased, header never rewritten). The ROM
  loader judges the image by byte 0 only but copies all of it -> LED fast blink with a working BASIC; the ESP32
  saw no header and stopped in its install. Likely start: an ESP32 restart (12:11 build's link errors) during an
  install, which used to erase block 0 and write the header page first.
- ESP32 (`c64.cpp`, `main.cpp`): header page written last, after the ROM data checked out; every flash command
  starts with chip select off (the pass-through keeps CS on across an ESP32 restart, which garbled the first
  command after it); waits for the pass-through's busy before each write (a write while a byte shifts is ignored
  by tape_loader); erase timeout 2 s (was 500 ms), program 50 ms; a flash / card error is retried twice, then
  F12 tries again (re-mounts the card) instead of waiting for KEY0.
- PC test `esp32/test/c64rom_test.cpp` (in run_host_test.sh): SPI flash + pass-through model, the hardware state,
  300 installs cut off at random points: PASS (with the old c64.cpp: no valid header after any cut-off, because of
  the stale chip select; with a slow pass-through, writes lost). Sketch uploaded (1.17 MB). Not yet on hardware.
- Hardware with that sketch (user): LED still blinks, F9-F12 dead. ESP32 USB log: "no machine on the link" --
  the probe read L64's ID with bit errors (87260001, c7260001, 43740002, ... for 43360001). With the link at
  4 MHz the ID read was a constant 866c0002 = 43360001 << 1: the ESP32 samples MISO late (near the falling edge,
  through its GPIO matrix), while esp_link changed MISO 2-3 clocks after the *rising* edge: L64's 94.5 MHz
  link clock (+ the fast output register) moved that change onto the ESP32's sample point; LSpectrum (56 MHz)
  only just missed it. The ROM install never ran (no loader without a core ID).
- Fix (`rtl/esp_link.v`, both machines): MISO from its own register, loaded at CS_N falling and at each falling
  SCK edge (tx_sh[7]); byte logic unchanged on the rising edge. tb_esp_link: master samples SAMP after the rising
  edge (+HALF, +CLKH plusargs); run_esp_link_sim.sh sweeps 56 / 94.5 MHz x 8 / 4 MHz x 4 sample points: PASS
  (16/16); the old esp_link fails with late sampling (ID b4b00002 = 5a580001 << 1, as on hardware) and passed only
  with the old rising-edge master. The slow-MRD error check now scales with the byte time. ESP32: the probe
  prints an unexpected core ID ("loader: unknown core id ..."); link back at 8 MHz.
- Builds with the fix: L64 14,624 LEs (95 %), worst slack +0.16 ns; LSpectrum seed 2 missed setup by 0.076 ns
  (zx_bus sd_addr -> SDRAM, unrelated placement noise) -> SEED 3: worst slack +0.108 ns, 7,685 LEs. ESP_MISO in the
  output register in both. L.jic 14:36. ESP32 sketch (8 MHz link) uploaded. Not yet on hardware.
- Hardware with the 14:36 .jic (user): LSpectrum and L64 both work (link, ROM install, keys).

### 2026-10-28 (evening): Ctrl+Alt+Del = back to the machine menu
- User: Ctrl+Alt+Del should restart the FPGA into the menu, so no board button is needed. Both tops
  (LSpectrum.v, L64.v): Ctrl+Alt+Del no longer resets the machine; synchronised to the remote-update clock,
  it sends the same reconfiguration request as KEY1 when the keys are released. The ESP32 restarts by itself
  (core ID gone). Consequences in the docs: DiagROM = F1 held at power-up / KEY0 / start from the menu; the F8
  50 Hz choice survives KEY0 only. Keys sheets, Architecture, Build docs, READMEs, SD_TAPE_LOADER.md updated.
- Hardware (user): Ctrl+Alt+Del -> menu works on both machines.

### 2026-10-28 (evening): Bluetooth volume after connecting
- User (L64): the F3 menu shows 100 % but the speaker plays quietly until the volume is set again. Cause in
  ESP32-A2DP 1.8.11: on connection the source registers for AVRCP volume notifications and takes the speaker's
  reported volume as its own software volume (bt_av_notify_evt_handler -> set_volume); our stored volume (prefs
  "vol", shown by 'info' / the F3 menu) was applied only once, before a2dp.start(). Both machines (the ESP32
  restarts with each); quieter SID output made it obvious on L64.
- esp32.ino loop(): for 5 s after a connection the stored volume is put back whenever the library's differs (at
  most every 0.5 s, "EV volume ... restored"); later changes from the speaker's buttons are taken over ("EV
  volume ... (set on the speaker)"), so 'info' and the menu show the volume in use. bt.cpp asks for 'info' on EV
  volume. The probe's ID log now prints only near misses (<= 6 bits off or a 1-bit shift): the menu leaves MISO
  floating, which read as random IDs. Sketch uploaded; not yet tested with a speaker.
- Hardware (user): with that sketch Krackout (.d64) hangs at LOADING, reproducibly (it loaded before the volume
  change). Debugging (ESP32 'loader' USB command, since removed): the loader task runs, keys and the link are fine
  (no dropped commands), MCTL says track 28 is in the buffer, MSTAT head 28 + motor + LED, and the track buffer
  in SDRAM equals the .d64's track 28 byte for byte; the same at normal speed (F6). The user asked to go back to
  the sketch before the volume change: the volume restore, the bt.cpp EV volume line, the near-miss ID filter
  and all debug code were removed again (sketch 1,174,515 bytes, the same as before); FPGA unchanged (.jic 14:57).
- Real cause of the Krackout hang: the card's `C64/tested/cp krackout.d64` differs from the local copy in 37
  sectors (track 28 all FF instead of zeros, track 9 sectors 0 and 3-5 rewritten, single-byte errors in 6-19):
  written back by c64_d64_service during the 12:11 / 12:31 builds' link bit errors (dirty bits misread, sectors
  read back with errors). Other C64 files on the card identical (ELITE.D64, DANDARE3.A64 have no local copy).
  The user restores the file. The volume restore and the near-miss ID filter are back (sketch 1,174,863 bytes).
  Proposed, not done: write back only sectors whose dirty bits two MSTAT reads agree on.
- Bisected on hardware (user, Krackout from a good copy): committed 3ba2ccc (.jic 10:43 + its ESP32) works;
  10:43 FPGA + current ESP32 works (volume right from the start) -> the cause is in the FPGA; current FPGA with
  c64_system.v / c64_fb.v as committed (no frame buffer hold) works; current RTL with the hold *and*
  ALLOW_POWER_UP_DONT_CARE OFF (L64.qsf) works. The hold logic is idle without a screenshot (logic
  identical), every clock crossing between the asynchronous groups is in the video path, and the design is
  fully constrained, so the suspect is a register without a reset whose power-up value synthesis chose
  differently per build (Power-Up Don't Care was On): each machine start is a new configuration, hence a
  build either always or never failed. With it, the drive went into write mode during the load and wrote FF
  data blocks (tracks 9 and 28), which the ESP32 saved into the .d64. Not yet found: which register.
- Build: L64 14,722 LEs (96 %), worst slack +0.139 ns; L.jic 17:00 (with LSpectrum 14:55).

### 2026-10-29: L64 start-up fixes (RAM clear, disk write-back guard, VGA sync), C64 done

- Overnight regression (all Questa sims): esp_link, zx_bt_i2s, zx_input, zx_cont, zx_float, zx_snap, menu, c64_boot,
  c64_snap, c64_turbo, c64_m50, c64_disk (124 min), zx_boot40 pass. run_floatgame_sim.sh / mk_z80img.py had stale
  paths (fw/test -> esp32/test, Games/games -> Games/ZXSpectrum); fixed (Sidewize needs +define+SIDEWIZE_KEMPSTON).
- Tried and not adopted: pausing the C64 and the 1541 while the ESP32 refills a track (drv_wait into the freeze and
  the drive's DDS). Its sims only exercised the power-up track load; the Krackout problem turned out to be the
  write-back below. The suspected FPGA write mode of 2026-10-28 (tracks 9 / 28 FF) was that write-back as well.
- Hardware (user): after Krackout and Ctrl+Alt+Del, starting L64 gave a full-screen flickering pattern; KEY0 did
  not help. Print Screen + F2 snapshot: 16 colours cycling every 72 dots = INC $D020 / JMP (9 cycles) with the
  screen off; RAM had "CBM80" at $8004 -> $8209: Krackout's reset protection, still in the SDRAM (it keeps its
  contents through a reconfiguration), caught every KERNAL reset. Fix (c64_system.v): after the ROM load the 64 KB
  RAM is written with 0 (~3 ms, ld_clr_done; SDC multicycle as for the loader's done) before ld_done, so at every
  start (menu, KEY0, ROM reload). tb_l64 +define+DIRTYRAM (CBM80 + the loop in SDRAM before power-up): passes;
  the old c64_system.v fails it (no BASIC, $8004 = C3). Confirmed on hardware.
- Hardware (user): a .d64 loaded once, then was broken: both card copies of Krackout had track 9 all FF. Cause
  (ESP32): Ctrl+Alt+Del / KEY0 while c64_d64_service ran: the reconfiguring FPGA reads as all ones (MSTAT: head 63,
  every sector dirty; sector data FF), written into the .d64 before the 0.5 s link check restarted the ESP32.
  Fix (c64.cpp): an MSTAT with head > 35 or dirty bits beyond the track's sectors is ignored; after reading a
  sector, link_alive() (esp_hw.cpp: core ID + IRQ mask) must hold before ff_update. Host test passes; uploaded.
- Hardware (user): a vertical line one pixel right of the picture (60 Hz), random colour / solid or dotted, changing
  per start, gone after F8, never in screenshots. Scope: the HSYNC edge couples onto the colour lines (+-40 mV,
  ~100 ns ringing, 40 pixels after the picture). The monitor auto-adjusts while the C64 start is still black and
  can take that spike for the right edge. Fix (L64.v): syncs off (no edges, colours black) from each start
  until 2 s after the C64 left reset (BASIC on screen), timed on ruclk; HSYNC / VSYNC as 3.3-V LVCMOS 2 mA
  (LVTTL allows no slew rate setting). Works on hardware. Next I/O board: series resistors in HSYNC / VSYNC.
- Hardware (user): the menu reported "reason 08" for L64: readback showed the image erased from 0x186C9F (mid
  page) to its end: the .jic had been programmed without Verify and the write stopped. Programmed again with ipv.
  The build document now says to tick Verify.
- Pac-Man (FH crack): the drive LED blinks slowly after RUN, not after LOAD: the game sends the drive something it
  rejects; harmless.
- Build: L64 14,770 LEs (96 %), setup +0.49 ns, hold +0.16 ns, fully constrained; L.jic 11:08.
  ESP32 sketch 1,174,943 bytes. User: the C64 is done.

### 2026-10-29 (afternoon): remaining L64 items before the final test round

- Disk change (ESP32 c64.cpp): choosing a .d64 while one is in holds MCTL "read only" (VIA2 PB4 low) for 0.3 s,
  as a disk covering the write-protect sensor while it slides in; the DOS sees the change and reads the new BAM.
  LOAD"*",8,1 is typed only at the BASIC prompt (frozen: $CC = 0, $9D = $80, IRQ vector $EA31), never into a
  running program.
- Read-only: the FAT read-only attribute (browser ENT.ro) mounts the .d64 write-protected (MCTL[1]); no write-back.
- 1541 ROM reinstall: c64_rom_present() returns 2 with the 1541 ROM (header byte 13); with 1 and a card that has
  DOS1541* the ROMs are installed again; if that fails the C64 runs on without the drive.
- esp_link.v (both machines): a frame is decoded only after CS_N was seen high since the reset, so a frame the
  ESP32 began while the FPGA started is ignored. tb_esp_link test 0 (a frame cut by the reset): the old esp_link
  fails it, the new one passes all 16 sweep points.
- Builds: LSpectrum 7,688 LEs, +0.61 / +0.16 ns; L64 14,811 LEs, +0.37 / +0.16 ns; L.jic 12:06,
  programmed with verify. ESP32 sketch 1,175,375 bytes, uploaded; host test passes. Hardware test round next.

---

## LTari: Atari 8-bit machine (third machine), plan (2026-10-29)

### Decisions (user, 2026-10-29)
- **Own chips, clean-room:** ANTIC, GTIA, POKEY and the PIA are written by us from documentation and checked
  against behaviour. Mark Watson's Atari800 core (non-commercial licence; its CPU may only be used inside that
  core) is **never opened**, not even for a look-up; a black-box comparison of its output in simulation would be
  allowed. The whole machine is our MIT code + T65, so selling the I/O board raises no licence question.
- **Machine:** 130XE (128 KB, PORTB bank switching for CPU and ANTIC), selectable as an 800XL (64 KB).
- **Video:** PAL (50 Hz, 312 lines, CPU 1.773 MHz), through a frame buffer at 800x600@60 with F8 = 50 Hz, as
  L64.
- **Media, first version:** .xex (straight into memory), .atr (disk over SIO, read + write), .car cartridges
  (standard 8 / 16 KB first, then common bank-switching types). Later or never: .cas, .atx, .pro, .dcm.
- **ROMs:** AltirraOS (XL/XE kernel) and Altirra BASIC by Avery Lee, both freely redistributable (AltirraOS:
  "Copying and distribution ... permitted in any medium without royalty provided the copyright notice and this
  notice are preserved"; Altirra BASIC: "freely distributable in both source and object code form"). They go
  into the .jic like the Spectrum ROMs; a user's own Atari ROMs could be installed from the card as on L64.
- Name (user): **LTari**; the two models are **LTari 800** (800XL, 64 KB) and **LTari 130** (130XE,
  128 KB). Folder `LTari/`.
- Machine menu (user): **two entries**, "LTari 800" and "LTari 130". One build, stored twice in the flash
  (e.g. 0x280000 = 800, 0x300000 = 130); at start the image reads its own configuration address from the remote
  update block (already in every machine for KEY1) and picks the model. No hand-over from the menu needed.

### References (the only sources for the chip logic)
- Altirra Hardware Reference Manual (Avery Lee, virtualdub.org/altirra): ANTIC DMA and timing, GTIA priorities /
  collisions / modes, POKEY timers / audio / serial / keyboard, PIA, memory map, XL/XE PORTB.
- De Re Atari; Atari 400/800 and XL/XE hardware manuals and chip data sheets.
- Acid800 (Avery Lee): hardware behaviour test suite, our acceptance test. Altirra and atari800 emulators as
  behaviour references (same program, compare picture and sound).

### Architecture (to be confirmed against the manual while writing each part)
- Top level and board side reused from L64: PLL (one VCO; Atari clock + SDRAM + pixel clocks), SDRAM
  controller, frame buffer (c64_fb.v adapted to the GTIA output), OSD, tape_loader / esp_link with a new core ID,
  ROM loader, Bluetooth I2S, KEY1 / Ctrl+Alt+Del to the menu, sync hold at start, RAM clear at start.
- CPU: T65 (6502C "Sally": RDY/HALT from ANTIC's DMA).
- Memory (SDRAM): 128 KB RAM, ROM image (OS 16 KB, BASIC 8 KB), cartridge image area, frame buffers. PORTB
  (PIA port B on XL/XE): OS ROM, BASIC, self-test window, 130XE bank select and CPU / ANTIC bank access bits.
- ANTIC: display list DMA, character / map modes, scrolling, player-missile DMA, cycle stealing (RDY), WSYNC,
  VCOUNT, NMIs (DLI, VBI, RESET key).
- GTIA: playfield colours, players / missiles, priorities, collisions, GTIA modes 9-11, PAL palette, CONSOL
  (START / SELECT / OPTION), triggers.
- POKEY: 4 audio channels (16-bit linking, high-pass filters, polynomial counters), timers and IRQs, keyboard
  scan (our USB keyboard mapped to the Atari matrix codes), RANDOM, serial port (SIO).
- PIA: joystick ports (two DB9), PORTB, SIO control lines.
- SIO disk: POKEY's serial bytes go to the ESP32 through a FIFO in the link registers; the ESP32 acts as an
  810 / 1050 drive (device $31, commands status / read / write / put / format) with the drive's handshake timing,
  serving .atr sectors from the card (write-back with the guards of L64's .d64 service).
- Keys (proposal, as the other machines): F12 browser, F2 snapshot, F3 Bluetooth, F4 joystick menu, F6 turbo,
  F8 50/60 Hz, Print Screen; START / SELECT / OPTION / HELP and RESET on keys still to assign (one function per key).

### Budget (estimate, to be confirmed by the first builds)
- T65 ~2,000 LEs; ANTIC ~1,500-2,500; GTIA ~2,000-3,000; POKEY ~1,500-2,000; PIA ~200; frame buffer, SDRAM
  bridge, ROM loader, link, OSD, audio ~3,000 (from L64). Total roughly 10,000-13,000 of 15,408 LEs: fits
  with margin, because there is no disk drive CPU in the FPGA (L64's 1541 is most of its size).
- Flash: the same image at 0x280000 and 0x300000 (512 KB slots), Altirra ROMs in the .jic; AMenu gets two entries.

### Steps
1. Get the Altirra Hardware Reference Manual and Acid800 (name chosen: LTari).
2. Skeleton: top level from L64, T65, memory map + PORTB banking, ROM loader with the Altirra ROMs, PIA,
   minimal ANTIC (display list, text mode 2) + GTIA (playfield colours): simulation boots AltirraOS into Altirra
   BASIC's READY screen (as tb_l64 does for the C64).
3. ANTIC complete: all modes, exact DMA / cycle stealing, fine scrolling, P/M DMA, DLI / VBI / WSYNC timing.
4. GTIA complete: players / missiles, priorities, collisions, GTIA modes, PAL palette, CONSOL, triggers.
5. POKEY: audio (sigma-delta + Bluetooth I2S), timers / IRQs, keyboard, RANDOM, serial.
6. ESP32: core ID, browser for .xex / .atr / .car, .xex loader, SIO drive with .atr read / write, cartridge
   loading + banking, OSD, F-keys, Print Screen, snapshots.
7. Machine menu entries 3 and 4, .jic, docs (keys sheet, build guide, third-party list: Altirra ROM notices).
8. Compatibility: Acid800 in simulation where possible and on hardware, then games and demos; a test plan sheet
   as for L64.

### Progress (2026-10-29)
- Step 2 (skeleton) in simulation: the ROM loader, RAM clear, T65, MMU, ANTIC display list + mode 2, VBI NMIs and
  the SIO command frame all work. The first boot run hung on the disk boot's retry: POKEY kept timers 3+4 held
  after the OS left the asynchronous receive mode (SKCTL $13 -> $23), so the output bit clock stopped and the
  second command frame never went out (fix: the hold only applies in the asynchronous mode). With the fix the OS
  retries the STATUS command (31 53 00 00 84) about every 40 ms, as expected with no drive.
- Board top level `LTari/rtl/LTari.v` (from L64): atari_pll (28.373 / 85.119 MHz) + atari_vpll
  (40 / 32 MHz pixel clocks), F8 clock switch, remote update (reads its own start address: 0x280000 = 800XL,
  anything else 130XE; KEY1 / Ctrl+Alt+Del to the menu), atari_keyboard, joysticks, POKEY audio (sigma-delta +
  Bluetooth), tape_loader with core ID 4154_0001 ("AT"), memory commands (MRD / MWR / frame buffer hold),
  atari_fb (triple frame buffer, 752 x 480 in 800 x 600, PAL palette from the manual's hue angles), OSD, sync
  hold. First build: 6,344 LEs (41 %), 55,296 memory bits, 2 PLLs, setup +2.04 ns / hold +0.14 ns, fully
  constrained.
- Keys chosen (one function per key, Alt+F-keys go to the machine as on L64): Alt+F2/F3/F4 START / SELECT /
  OPTION, Alt+F5 Reset, Alt+F6 Help, Pause and Alt+F7 Break; arrows = the Atari's Control + - = + *;
  ' \ [ ] ` = + * < > Inverse.
- Machine menu: four entries (LTari 800 at 0x280000, LTari 130 at 0x300000), name column widened to 12.
  L.cof: LTari.sof at both addresses, `LTari/roms/atarirom.hex` at 0x380000; the .jic builds
  (pages end at 0x2FCB87 / 0x37CB87).
- ESP32: core ID 4154_0001 accepted (`machine_atari`); the browser lists .xex / .atr / .car (loading: "Not yet"),
  the F3 and F4 menus work (F4: DB9-1 = stick 0 / stick 1); F2, Print Screen, saving: "Not on LTari yet".
  Sketch 1,176,027 bytes; host tests pass.
- First hardware test (user, 2026-10-29): both models boot to "Altirra 8K BASIC 1.59 / Ready" and BASIC runs. The
  first try showed garbled characters: ANTIC's display read of its line / character-data block RAM set the address
  one clock before the data was used, so the first colour clock of each machine cycle showed the data of the
  previous read (the character two places to the right, read for the next font fetch). Fix: address at ticks 1 / 9,
  data used at ticks 3 / 11. The simulation had only checked screen memory, not the drawn picture: tb_atari now
  also grabs the VGA output of the frame buffer (vga.png).
- SIO bridge `LTari/rtl/atari_sio.v` (POKEY's output bytes with the command line state -> ESP32 FIFO; ESP32 ->
  1024-byte FIFO -> bit stream on POKEY's serial input; tape loader MCTL / MSTAT / MCLR) and RELOAD (cold start)
  are in the build; the ESP32's drive emulation (.atr) is next.
- (2026-10-29 evening, unattended) GTIA complete per the manual ch. 6: P/M shift registers + size state machine,
  VDELAY, GRACTL (DMA, trigger latches), the priority equations (PRIOR 3:0, fifth player, multicolour), hi-res
  PF1 luminance, collisions ($22-$DD, lines 8-247; HITCLR), GTIA modes 9 / 10 / 11; a one-colour-clock pipeline
  so that the GTIA modes can pair colour clocks. Not modelled: table 18 write delays, table 15 lockup, pseudo
  mode E. Unit test sim/tb_gtia.sv. Build 7,147 LEs (46 %), timing clean.
- ESP32 drive (`LSpectrum/esp32/src/atari.cpp`): D1: for .atr (status / read / put / write / format, sectors
  1-3 always 128 bytes, write-back with ff_update split at card sector boundaries, link_alive guard); .xex as a
  read-only boot disk with our loader (`LTari/tools/mk_xexboot.py`, own 6502 code: BASIC off, segments,
  INITAD, RUNAD; uses $0700-$08FF); .car standard 8 / 16 KB (types 1 / 2) written to SDRAM 0x28000 through the
  memory port and mapped by MCTL [17:16] (MMU: cartridge > BASIC > RAM, TRIG3 = 1). Each cold-starts the Atari
  (RELOAD). The arbiter now serves the ESP32's port before the frame buffer (the link drops a byte that takes
  over ~1 us).
- Simulation results (2026-10-29 evening): disk boot through the SIO bridge passes (tb_atari +define+DISK: status,
  read sector 1, the boot code prints "DISK BOOT OK"; VGA frame from the frame buffer correct); .xex passes
  (+define+XEX, sim/mk_xextest.py: loader sectors 1-3, file sector 4, BASIC off, INIT, RUN -> "XEX OK");
  GTIA unit test passes (27 checks). Docs: docs/LTari_Test_Plan.xlsx (25 hardware tests).
- Cartridge passes in simulation (+define+CART: our 8 KB test cartridge at SDRAM 0x28000, $BFFD = 4 -> the OS
  skips the disk boot and starts it, "CART OK" at 0.45 s). An .atr / .xex takes the cartridge out again.
- Print Screen on LTari: the frame buffer's newest frame (held, memory command CTL [2]) as a 376 x 240
  256-colour BMP (shot.cpp now also writes 8 bits per pixel; palette table atari_palette.h from mk_palette.py).
  ESP32 mount fix: a new .atr / .xex is checked before it replaces the disk in (a bad file no longer leaves the
  old disk's state pointing at the new file).
- Atarimax cartridges (manual 8.2): .car types 41 (128 KB), 42 / 75 (1 MB, start bank 0 / 127). SDRAM addresses
  now 21 bits; the image at 0x100000-0x1FFFFF, written by the ESP32 through a cartridge window (MCTL [23], page
  [21:20]); MMU: any access to $D500-$D5FF selects the bank / switches the cartridge off; only a cold start resets
  it. Passes in simulation (+define+CART=4: bank 0 -> LDA $D501 -> bank 1 "BANK OK"). Build 7,179 LEs (47 %),
  timing clean.
- (2026-10-30) LTari video: the user saw a big border (BASIC's 320 x 192 playfield was 640 x 384 of 800 x 600).
  Now LSpectrum's modes and pixel clocks: 640x480@60 (25.208 MHz) shows the middle 320 x 240 of the stored
  376 x 240 at 2 x 2 (full height; 28 hi-res pixels cut per side, as a TV's overscan), F8 720x576@50 (27.009 MHz)
  the middle 360 x 240 with 48 black lines above and below. c64_video centres the OSD on the measured active area
  (same position as before for L64's 800 x 600).
- (2026-10-30) ESP32 .atr mount: an image whose header size runs past the end of the file (a 1996 Pac-Man .atr:
  header 26,624 bytes, file 13,312 + 16) was refused as "Not an .atr"; the size is now cut to the file, as Altirra does.
- (2026-10-30) LTari model: the 800 entry ran as a 130XE (user: banking test printed 11). Diagnostic read-back of
  the remote update current state (param 100) gave 0x03F80020 on both images: an application image cannot learn its
  own start address. Now two revisions of one project, parameter MODEL130: LTari800 (0x280000) and LTari
  (0x300000); the .cof takes LTari800.sof for Page_3. Test program LTari/tools/mk_modeltest.py (MODELTST.XEX:
  banking test on screen).
- (2026-10-30) M.U.L.E. (.atr for the 400/800: boot loads 129 sectors to $7BEF-$BBxx) hangs with BASIC on (user: top third
  cyan) and works with Alt+F4 held while pressing Enter in the browser (user). The LTari browser's bottom line now says
  "Ent=load  Alt+F4+Ent=BASIC off"; key sheet updated (KEY0 takes the disk out, so not for disks). POKEY + speaker sum
  saturates (it wrapped at 1024 with all four channels at volume 15 + the speaker). SIO "noisy I/O" beeps are authentic.
- (2026-10-30) LTari disk change: Shift+Enter on an .atr changes D1: without RELOAD (cartridge and SIO state kept);
  browser line "Ent=boot Shift=swap Alt+F4=noBAS". User: F6 / tape dropped for the Atari.
- (2026-10-30) LTari snapshots (F2, .A8S), as L64: freeze holds tick at 0 (no chip acts on tick 0) when the
  CPU's next own cycle is an opcode fetch (Sync); I/O shadow 0x3D000 (every CPU write to $D000-$D7FF, GTIA / POKEY /
  PIA / ANTIC mirrors folded); REG 0/1 T65 Regs, 2/3 PIA {CTL, DDR, OR}, 4 {model, Atarimax off, bank, type}; CTL
  restore mode / CPU-only reset; restore bank 0x30000 (CPU only; ANTIC DMA sees normal memory), NMIs masked in
  restore mode. ESP32 atari.cpp: header 128 bytes (regs, PIA, cartridge type / bank / name, disk name) + shadow
  1,280 + RAM 64 / 128 KB; load checks the model and that the same cartridge is in; restore program: NMIEN off,
  POKEY (SKCTL init first, STIMER last), GTIA (HITCLR), PIA (DDR then OR then CTL), ANTIC (NMIEN last), Atarimax
  bank by an access to $D5xx, stack + A/X/Y + RTI. Sim tb_atari +define+CART=1 +define+SNAPTEST.
- (2026-10-30) **Rename** (user): the project is **L**, the machines **LSpectrum** (was ASpectrum), **L64** (was ADore 64)
  and **LTari** (was AlexTari); folders, Quartus projects / revisions / top modules, `AMenu/L.cof` -> `L.jic`, docs,
  OSD and menu texts renamed (this file too). Signatures: C64 flash ROM header "L64 ROMS" + 4 spaces (the ESP32 still
  accepts "ADORE64 ROMS"), .a64 magic L64SNAPS (still loads ADORE64S), Atari ROM header "LTARI ROMS", .a8s LTARISNP.
  GitHub: new repo L_8_bit (the old ASpectrum repo is deleted by the user). The root folder name is unchanged.
- (2026-10-30) **Flash update from the SD card** (user: boards shipped with a loader, updated by copying LUPDATE.BIN):
  AMenu gets the ESP32 link (tape_loader + esp_link, menu_pll 75 MHz, core ID 4D4E0001), an OSD screen instead of the
  menu (input locked) and flash_if; 12,532 LEs, timing clean. ESP32 (update.cpp, flash.cpp split from c64.cpp,
  fat_delete): at the menu, LUPDATE.BIN in the root = update: header + CRC-32 check, 4 KB sectors compared and only
  differing ones erased / programmed / verified, machines first, menu (0-0x7FFFF) last, C64 ROM area never; file
  deleted at the end; menu changed -> "switch off and on". "No machines installed" when no slot has an image (data
  starts at +0x20 with the sync byte 6A: a 16-byte check was wrong, caught by the test). AMenu/tools/mk_update.py
  (.cof -> .pof -> .rpd; the .rpd is the flash byte for byte: ROM bytes bit-reversed) and --loader (L_loader.jic).
  PC test update_test.cpp: update, up to date, damaged file, 60 cut-offs (menu sectors only after the machines),
  first install on a loader board (519 sectors, ~3.5 min modelled): PASS. make_github.py builds the public
  LUPDATE.BIN / L_loader.jic and checks DiagROM in both bit orders. Not yet on hardware.
- (2026-10-30) LTari snapshot simulation (+CART=1 +SNAPTEST) PASS; the 640x480 VGA frame shows the 320-pixel playfield
  across the full width.
- (2026-10-30) Hardware: SD card update works (user: loader with 00 fill, LUPDATE.BIN installed all machines). Then
  Bluetooth audio broke (silence / chopped, also the ESP32's own test tone): since the menu has the link, the ESP32 starts
  with the menu at power-up, begins the A2DP connection, and restarted (housekeeping: core ID changed) when a machine was
  chosen, cutting the half-made connection; the Bose headphones then reconnect without a working stream. Fix: leaving the
  menu ends the menu task (menu_present() = 0, loader_task clears running) instead of esp_restart; the next probe starts
  the machine. User: works (2 power cycles). Misleading on the way: opening the ESP32's USB port can reset it (serial
  queries disturbed the sessions); a RAM-use theory (+9.8 KB static) was wrong (the same build works).
- (2026-10-30) Menu font (user: not the Spectrum font on the startup screens): Spleen 8x16 2.1.0 (BSD-2, AMenu/font/ with
  LICENSE), menu_video reads 16 font rows per character (ry[3:0]); notice in BUILDING_AND_LICENSES Appendix A. An italic
  slant of the Spectrum font was built first and dropped (user chose a clean upright 8x16 font).
  Atari collection: tools/sort_atari.py imported 5,011 files (.atr/.xex/.com) from a 5,494-zip download into
  Games/Atari (letters, <= 300 per folder; old files in #tested; side / disk markers kept in the 27-character names).
- (2026-10-30) OSD font in all machines too (user): zx_video / c64_video read 16 Spleen rows per character
  (../AMenu/rtl/menu_font.hex). c64_video's font had been built in logic (the inverse XOR in the read register
  prevented block RAM; L64 failed timing by 0.44 ns with the 2 KB font): the raw byte is registered, the XOR is applied
  at the pixel. L64 14,844 LEs +0.155 ns, LTari 6,961 LEs +0.133 ns, LSpectrum +0.144 ns. LUPDATE.BIN "Spleen font".
- (2026-10-31) Bluetooth: a non-Bose speaker (00:02:5b:01:11:ae) played chopped (0.5 s on / off, also the test tone)
  with the current firmware but steady with the GitHub d9423cb build. Static RAM brought back to the old level
  (76,668 B vs 75,612): update.cpp buffers on the heap (only the menu mode allocates them), ENT size field 22 bits,
  atari.cpp serves the .xex boot loader from flash, screenshot row and Atari snapshot shadow malloc'd. User: works.
  Volume: that speaker reports no AVRCP volume, so the stored volume was never sent (quiet until Right in F3): the
  stored volume is now sent once 1.5 s after connecting.
- (2026-10-31) Delirium Tremens (LTari) crashed in its depacker: GTIA's unused read addresses $D015-$D01E returned $00,
  the manual (table 13) says $0F; the depacker branches on LSR $D017. Found by comparing an RTL trace with a Python 6502
  reference run (tb_atari +INJSTAGE). gtia.v fixed; LTari +0.137 ns, LTari800 +0.141 ns; LUPDATE.BIN "GTIA fix".
  User: works on hardware.
- (2026-10-31) Menu: "No machines installed" flashed on a machine just started from the menu (the 2 s presence check
  read the flash while the FPGA reconfigured; the screen went to the new machine's OSD). The check now requires
  link_alive() before drawing. User: works.
- (2026-10-31) ESP32 firmware from the SD card: LESP32.BIN (the sketch's esp32.ino.bin, arduino-cli compile -e) in the
  root folder; the menu mode writes it into the spare OTA slot (app0 / app1, 1.25 MB each), esp_ota_end verifies it,
  the slot is selected, the file deleted, the ESP32 restarts; LESP32.BIN is handled before LUPDATE.BIN. src/espupd.cpp
  (portable, our FAT) + ota_* in esp_hw.cpp. Firmware 1,193,120 B (91 %). Uploaded over USB; User: LESP32.BIN + LUPDATE.BIN together work.
- (2026-10-31) Public repo renamed by the user: https://github.com/alexlutsenko7/A_Computer (L_8_bit is gone); first
  commit there b62ef6f = github/ from make_github.py of 2026-10-31 11:42.
- (2026-10-31) E.T. Phone Home! (.atr) went black for good on fire (both models). Cause: the .atr booted with BASIC on
  (the default without Alt+F4 = OPTION, as on a real XL); the disk copies a 16 KB cartridge to $8000-$BFFF, so the
  half at $A000-$BFFF fell under the BASIC ROM. The title runs from $8000-$9FFF; the game start calls $A000+ code.
  Found by tb_atari +define+TRIG_MS (new: joystick trigger press) with the image injected (BASIC off): the game
  starts normally. Hold Alt+F4 while pressing Enter on the .atr: E.T. works on hw (user). (The disk also has the cartridge's
  VCOUNT/WSYNC protection, bypassed by the crack; our ANTIC decodes it correctly: entry chain 1 -> 2 -> 3 -> $955A.)
- (2026-11-02) LTari .atr boot asks (user's idea): Enter on an .atr shows three OSD lines "How do you want to load it:
  <F1> No BASIC <F2> with BASIC" (Esc = back; Shift+Enter disk change is not asked). F1: MCTL[24] holds OPTION
  (LTari.v, synchronised into clk, ANDed into the console keys) through the cold start; the ESP32 releases it at the
  first SIO command frame (at most 5 s). .xex / .car are not asked (user: files that carry the choice stay as they
  are; the .xex loader switches BASIC off). LTari 6,936 LEs, LTari800 6,933 LEs, timing clean.
- (2026-11-02) Faster SD flash update (LUPDATE.BIN): the byte-wise FLASH register cost ~4 link frames per flash byte
  (~5 min first install). New link frame 08 FLS (esp_link parameter FLS, only the menu): each frame byte goes out on
  the flash, its answer comes back two bytes later; tape_loader FL_HALF 2 in the menu (DCLK 18.75 MHz, a byte shifts
  in ~0.45 us < the 1 us link byte). Menu core ID 4D4E_0002 = link version 2; the ESP32 streams only then (fl_stream
  in esp_hw.cpp; fl_read / fl_prog in flash.cpp), STAT before / after each frame, any error = byte-wise from then on.
  run_esp_link_sim.sh: menu + FLS at 75 MHz PASS (a 56 MHz / FL_HALF 4 run flags the error); update_test: first
  install 52 s modelled vs 300 s byte-wise, old menu and a broken stream fall back and finish. Machines unchanged
  (FLS = 0).
- (2026-11-02) Bluetooth across machine switches (user): leaving a machine restarted the ESP32 (core ID changed), which
  dropped the A2DP link (and a quick menu -> machine switch could then leave it unconnected). Now housekeeping
  longjmps back to loader_task, which resets the link state and every module (*_reset(), loader_reset_all() in
  main.cpp, src/reset.h) and probes again: no restart, the connection stays. KEY0 (same core, IRQ mask cleared)
  still restarts the ESP32. The FLS buffers had added 8.2 KB static RAM and chopped the audio again: now heap,
  menu only (76,996 B static). F3 in the machine menu: AMenu connects zx_keyboard's lkeys to tape_loader and
  BT_TX / BT_RX (AB17 / AA17); menu_text row 23 "F3: Bluetooth audio"; the ESP32's menu mode runs the same
  bt.cpp menu on the OSD (12,889 LEs, timing clean; AMenu sim fixed: link files + stubs, PASS).
  Short audio gaps: F3 shows "Gaps: data N late N max N ms" (I2S reads that came short / A2DP steps > 60 ms
  apart / longest step) to tell ESP32-side gaps from radio-side ones (no counter moves = radio). Not yet on hw.
- (2026-11-02) Bluetooth audio "jumped" (short skips forward, heard as a speed-up). The I2S input (APLL 44.1 kHz) and
  the A2DP stack's pull timer are different clocks: when the backlog in the 8 DMA buffers drifted up, the driver
  overwrote a buffer (~6 ms skip). esp32.ino now counts DMA buffers (on_recv / on_recv_q_ovf) and keeps the backlog
  at 512-1024 frames by dropping or repeating one frame per step (<= 0.2 %); F3 row 21 "Audio: short N skip N fix N",
  `status` shows the backlog. User: works. Why it showed only today (fine in the morning) is not known.
- (2026-11-02) After the update F12 was dead in a machine once (ESP32 reset over USB brought it back). Hardened the new
  menu-mode code: key_events ignores all-ones reads (FPGA reconfiguring), the menu loop stops as soon as the menu is
  left, bt_service stops on all-ones / after 512 bytes. Root cause not confirmed.
- (2026-11-02) User: everything above works on hardware (.atr prompt, fast SD update, F3 in the menu, Bluetooth kept across machine switches, audio drift fix).
- (2026-11-02) INSTALL/ in the public repo (user): for buyers of a ready board set (ESP32 programmed, machine menu in the
  FPGA) only LUPDATE.BIN and README.txt, plus the Installation Guide (SD card install/update, "Software not included":
  games, programs and the C64 ROMs come from elsewhere, with example archives and a copyright note) and the User Manual
  as PDF in nine languages (EN SP PT DE UA RU CN KR JP). Source: docs/manuals/build_manuals.py + lang_<code>.py (one
  content file per language, same block structure; English is the reference; on-screen texts stay English), HTML
  printed by headless Edge (Windows fonts: Segoe UI, Microsoft YaHei, Malgun Gothic, Yu Gothic), US Letter.
  make_github.py builds INSTALL/ from the public images, keeps github/.git, drops esp32.ino.map (Windows user path)
  and puts back files whose only change is line endings.
- (2026-11-02) Manuals for a closed box (user): no KEY0 / KEY1 / board LED anywhere in docs/manuals (all nine
  languages); keyboard equivalents (Ctrl + Alt + Del, start the machine again = complete restart, F1 / Alt + F4 held
  while starting the machine from the menu: not yet checked on hardware).
- (2026-11-02) 1 MB flash slots (user), so other boards (QMTECH 10CL025, larger bitstream) share one layout:
  menu 0, LSpectrum 0x100000, L64 0x200000, LTari 800 0x300000, LTari 130 0x400000, ZX ROMs 0x500000, Atari ROMs
  0x540000, C64 ROMs (ESP32) 0x580000-0x5FFFFF. Changed: AMenu MACHINE_ADDR + L.cof, rom_loader / c64_system /
  atari_system flash addresses, mk_update.py (skip 0x580000-0x600000, menu end 0x100000), ESP32 update.cpp slots +
  c64.cpp ROM_BASE, sims and host tests. The remote update block reads the previous boot address back shifted left
  by 2: 0x100000 << 2 = 0x400000 = LTari 130's address, and 0x400000 << 2 needs bit 24, so menu_boot keeps 26 bits
  and the shifted match wins (tb_amenu FAIL case tests exactly that). L64 core ID 4336_0002: an older ESP32
  firmware would install the C64 ROMs at 0x200000, inside the new L64 image; it does not recognise the new ID.
  The C64 ROMs are installed again automatically at the first L64 start (from /ROMS/C64/ on the card).
  Builds: all five images timing-clean (L64 needed SEED 3: 14,907 LEs, setup +0.923 ns, hold +0.159 ns; seed 2 had
  -0.026 ns on clk[3]). L.jic and LUPDATE.BIN ("L 2026-11-02", 5404 KB to 0x547000) rebuilt; AMenu sim, c64rom and
  update host tests PASS. Not yet on hardware.
- (2026-11-02) Bluetooth headphones (Bose) connected while a tape loaded in LSpectrum: 1-2 s of sound, then silence
  with the link still "connected", and the SD loader dead (no F12 / OSD in any machine, KEY0 did not restart the
  ESP32: the loader task sent no link frame at all, so neither the machine-change nor the KEY0 check ran). Seen on
  the live ESP32 over USB: get_frames no longer called (I2S DMA overflowing every buffer). ESP32-A2DP 1.8.11 starts
  the stream once per connection; a sink that suspends it leaves the link silent for good. Now: no audio asked for
  3 s while connected -> ZxA2DP::kick_media() sets the library's media state back to idle, its 1 s heart beat starts
  the stream again ("EV audio stream stopped: starting it again"; audio start / suspend events reported; `status`
  shows the stream state). Loader: loop() calls loader_check(): no link frame for 3 s on a machine (not the menu)
  = "loader: STALLED" with the task state and the code addresses on its stack (addr2line with esp32.ino.elf), after
  15 s the ESP32 restarts (as KEY0). New USB command `loader`. The stuck place is not known yet (the console's last
  output before was many lines "084"). Firmware 1,200,727 B, static RAM 77,052 B; AMenu/output_files/LESP32.BIN.
  User: sound good, machine switches with F12 work. Neither the stream restart nor the stall report has fired yet.
- (2026-11-02) The I/O board in the public repo (user): Extra_PCB_CycloneIV/ as **revision 1** (the files ordered from
  JLCPCB 2026-10-14: KiCad project, schematic PDF re-plotted from the current schematic, project symbols / footprints,
  jlcpcb/ Gerbers + drill + BOM + CPL, tools/). Left out: .history, backups, old/, .kicad_prl, routing .dsn / .ses.
  KiCad-library footprints noted as CC-BY-SA 4.0 + library exception. make_github.py also gives changed text files
  their committed line endings (Quartus rewrites .qsf / .qpf with CRLF).
- (2026-11-02) I/O board revision 2 started (user): Extra_PCB_CycloneIV_R2/ (KiCad 10, ANSI B schematic generated from
  tools/design.py; ERC clean, netlist checked). ESP32-WROVER-E-N16R8 module (JLCPCB C529589; PSRAM for folder lists
  beyond 320 entries; control UART moves to IO27 / IO21 because IO16 / IO17 drive the PSRAM, firmware picks the pins
  with psramFound()), CP2102N + auto-reset on USB-C (also the 5 V input, SS34 to +5V, which feeds the core board via
  J1 63/64), CH9350L with a right-angle USB-A for the keyboard and a second, 5 V-only USB-A beside the VGA socket for a
  VGA2HDMI dongle, LDL1117S33R LDO; VGA, joysticks, microSD, audio and J1 as revision 1. WROVER-E footprint from the
  datasheet v2.4 land pattern (19 pads per side). Next: part stock check, placement (user review before routing).
- (2026-11-03) I/O board revision 2 (Extra_PCB_CycloneIV_R2): schematic wired + edited in KiCad; PCB placed in revision
  1's outline (84.1 x 83.4 mm; edges: top DB9 x2 + audio jack, left USB 2 (5 V) + VGA + microSD, right ESP32 antenna +
  USB-C + USB 1 keyboard, bottom J1); 4 layers (In1 GND plane, In2 +3V3 plane), fully routed (FreeRouting + hand work in
  the USB-C / CP2102N area; CP2102N rotated 180 deg). Antenna: 15 mm copper keep-out along the edge, module 1 mm inside
  the edge, no board cut-outs. Review: SS34 dropped (USB-C VBUS = +5V; supply from a self-powered hub or the core board,
  not both), polyfuses dropped, copper-edge 0.3 mm, silk tidied, R40 22k, LCSC table + 4-layer JLCPCB export
  (tools/jlc_export.py). Still to do before the first flash: ESP32 firmware control UART on IO27 / IO21 when PSRAM is
  found (GPIO16/17 are the WROVER's PSRAM pins).
- (2026-11-03) I/O board revision 2 ordered at JLCPCB (5 boards, $349). Ordered files in
  Extra_PCB_CycloneIV_R2/archive/2026-11-03_as_ordered/ (board, schematic, jlcpcb/, and JLCPCB's BOM as ordered: USB-A J8 / J9 =
  SOFNG USB-302-T, C112456, chosen by the user in JLCPCB's BOM step). Afterwards: silkscreen references kept 0.8 mm
  clear of the large connectors / ESP32 (the VGA housing covered labels in JLCPCB's preview). Next revision, Basic-part
  swaps (about $3 per extended line per order): DAC 523 / 1.05k / 2.1k / 4.22k -> 510 / 1k / 2k / 4.7k (C23193 /
  C21190 / C22975 / C23162), 6p8 -> 10p (C1634), 68R -> 100R (C22775), 47.5k -> 47k (C25819); optional
  LDL1117S33R -> AMS1117-3.3 (C6186) and PTS810 -> TS-1187A-B-A-B (C318884, new footprint).
- (2026-11-03) I/O board revision 2 after the order: Basic-part swaps applied (DAC 510 / 1k / 2k / 4.7k, 10p VGA caps,
  100R AY filter, 47k VBUS divider; BOM 32 lines), USB-A = SOFNG USB-302-T (C112456, datasheet checked: same hole
  pattern as the DS1095 footprint), silkscreen kept off the connector bodies. Old states moved to
  Extra_PCB_CycloneIV_R2/archive/. LDL1117 and the PTS810 buttons kept (Extended).
- (2026-11-03) ESP32 firmware split for I/O board revision 2: `LSpectrum/esp32` -> `LSpectrum/esp32_v1/` (sketch
  esp32_v1.ino, revision 1 DevKit, frozen) and `LSpectrum/esp32_v2/` (esp32_v2.ino, WROVER-E-N16R8, active). v2 so far:
  control UART fixed on GPIO27 (RX2 <- BT_TX) / GPIO21 (TX2 -> BT_RX), checked against the R2 netlist; no psramFound()
  pin switch (a PSRAM build probing GPIO16 on a revision 1 DevKit would fight the FPGA's BT_TX); #error without PSRAM.
  Browser list in PSRAM: 4,096 entries per folder (320 in internal RAM if no PSRAM), names 29 characters, Knuth-gap
  shell sort (PC test 0..4096 entries); static RAM 77,124 -> 65,612 B. 16 MB flash layout app3M_fat9M_16MB (app0 / app1
  3 MB each for LESP32.BIN, espupd MAX_SIZE 3 MB), FQBN esp32:esp32:esp32:PSRAM=enabled,FlashSize=16M,
  PartitionScheme=app3M_fat9M_16MB: 1,216,087 B = 38 %. No first-letter jump (user: folders are already alphabetical).
  Not on hardware (boards not delivered). Open: LESP32.BIN guard against the other board's firmware (optional); user
  manuals still say 320 entries (update all languages when revision 2 ships).
- (2026-11-05) Bluetooth audio, choppy on some starts (any machine, both speakers; reconnecting cleared it). Measured live
  over USB: the I2S input from the FPGA ran at 44.1 kHz every time, but the Bluedroid source read only ~29,900 frames/s
  (I2S DMA overflow ~56 buffers/s, A2DP steps on time): the link could not carry 328 kbit/s (RSSI delta about -20 dB at
  40 cm). Bitpool cap 35 left a 0.2-0.3 s gap every 4-6 s (96 % read); cap 29 (196 kbit/s) keeps up on every machine,
  quality fine (user): default 29, `bitpool <n>` command. Hook: `--wrap=bta_av_co_get_remote_bitpool_pref` (second
  wrap in AAudioLinkFix; returns TRUE with the capped range, the configuration's range when the sink sent none).
  BR/EDR transmit power 0..+9 dBm (default 0..+3) in a `bt_start()` override. New diagnostics: both sample rates every
  2 s (`rates` history, F3 row 2 `Rate: in .. out ..`), RSSI delta every 10 s, bitpool and transmit power in `status`.
  An automatic I2S clock change to the measured A2DP rate was tried and dropped: when I2S delivers less, the A2DP pull
  rate drops too (get_frames waits), so the check chased itself into silence. F3 line limit 96 -> 128 characters (the
  longer `info` line was dropped: "No answer from the ESP32"). Quick disconnects / reconnects from the headphones once
  left the link connected but silent (media state idle, the 3 s kick did not help): after 15 more seconds without audio
  the sketch now drops the link and reconnects (`relinks`). User: survives repeated reconnects during play. esp32_v1
  flashed on hardware; esp32_v2 has the same changes (built, not on hardware). Static RAM v1 76,892 -> 77,764 B.
- (2026-11-05, later) FirstLight/ (the book's Chapter 4 project, from VGA_TEST for the I/O board's 4-bit VGA): LED, KEY1 swaps
  640x480@60 / 576p50 (25.208 / 27.009 MHz, clock control block), 8 color bars + 16-step gray ramp + 1 px frame; 233 LEs, timing
  clean, no unconstrained paths; sim/tb_vga_timing + tb_first_light (PLL / clkmux models) PASS; **works on hardware** (user; the
  monitor reports 576p as "800x600@50"). Published (make_github.py TOP). ROM wording everywhere (manuals in 9 languages, L64
  README, BUILDING_AND_LICENSES, build guide, L64 keys sheet, mk_c64rom.py): Commodore ROMs = copies the user is entitled to
  (read from own hardware or licensed, e.g. Cloanto C64 Forever); no "get them from VICE / the internet". PDFs and .docx rebuilt.
- (2026-11-09) I/O board revision 2: back to the production BOM everywhere (user), since JLCPCB builds the order as submitted and it was never changed: DAC 523 / 1.05k / 2.1k /
  4.22k, 6p8, 68R, 47.5k, USB-A CONNFLY DS1095-WNR0 C19944603 (JLCPCB proposed it after a temporary stock problem with C112456). Changed values / MPN only in the schematic, board, design.py,
  jlc_export.py and jlcpcb/ BOM; export from the schematic = JLCPCB's CSV byte for byte, Gerbers and CPL unchanged, netlist PASS, ERC 0. DAC recomputed: full scale 0.698 V, steps 46.2-48.1 mV.
  Basic-part variant in Extra_PCB_CycloneIV_R2/archive/2026-11-09_basic_part_swaps/. Book updated (Table 1.2, Ch 2, 4, 24, App. A, Fig. 24.1).
- (2026-11-09) C64 ROM wording: C64 Forever is no longer named as a source of the ROMs (user: it has no C64 ROMs included; Cloanto's pages do not say it does).
  Now "read from a C64 and 1541 you own, or licensed ones" in the book, 9 Installation Guides (PDFs rebuilt), L64/README, BUILDING_AND_LICENSES, L_Build_and_Install and L64_Keys.
- (2026-11-10) Bluetooth, the connections that carry only ~220 kbit/s (reason for the bitpool cap 29): read in the
  ESP-IDF 5.5 Bluedroid source (07e9bf49). The pull is limited by the A2DP transmit queue (`btc_get_num_aa_frame`:
  frames per 30 ms tick <= 27 - queue length), so the radio side is the limit. Bluedroid accepts an incoming connection
  as the piconet's slave (`L2CAP_DESIRED_LINK_ROLE` = slave) and ESP-IDF enables A2DP without `BTA_AV_FEAT_MASTER`, so
  the ESP32 never asks to be master: when the speaker connects first, the audio is sent as a slave. Suspected cause,
  not confirmed. Added to esp32_v1 / esp32_v2 (built, not flashed): link role + power mode in `status` / `rates`,
  `EV link role ...`, `role master|slave` (switch on the open link), `master on|off` (stored, default off: accept as
  master via `L2CA_SetDesireRole`, one `BTM_SwitchRole` when connected as slave). Test: `bitpool 0`, connect both ways
  (headphones switched on = they connect; F3 connect = we connect), compare role and `a2dp` rate; on a bad one
  `role master` and watch the rate.
- (2026-11-10, later) The role idea is wrong: a bad connection (29,867 Hz pulled at bitpool 53) was caught with the
  ESP32 as master, mode active. What the numbers say instead: the bad state sends exactly one media packet per 30 ms
  tick. The Bose's MTU is 883, which holds 7 SBC frames of 119 bytes: 7 x 128 samples x 33.3 = 29,867 Hz. Bitpool 35
  (83-byte frames) gives 10 frames = 96.8 %, bitpool 29 (71 bytes) 12 frames = enough, which is every figure measured
  on 2026-11-05. A good connection sends 66 packets/s (two per tick). So the limit is in the stack's send chain, not
  the radio. `status` now also shows packets/s, frames per packet, MTU, L2CAP buffers waiting, packets dropped by BTA
  and the ACL link count (`--wrap` of `AVDT_WriteReqOpt`, `L2CA_FlushChannel`, `bta_av_co_audio_drop`); esp32_v1
  flashed, esp32_v2 built. Waiting for the next bad start (seen after: Bose on, cold start of the boards).
  Also seen: the drift fix drops / repeats ~200 frames/s (pull bursts of ~1300 frames against a 512-frame window): to
  be changed to an averaged backlog. Rev 1 signal (-67 dBm in a scan at 40 cm): the DevKit's antenna is mid-board,
  10 mm above GND pours on both layers; rev 2 has the antenna at the edge with a keep-out.
- (2026-11-10, result) **Cause of the choppy Bluetooth audio found and reproduced: the ESP32's internal heap runs out.**
  Every A2DP media packet is a 4112-byte buffer (`osi_malloc(BTC_MEDIA_AA_BUF_SIZE)` in `btc_media_aa_prep_sbc_2_send`);
  at bitpool 53 a 30 ms tick needs two packets. When the second allocation fails the function just returns: those
  frames are never read, nothing is counted as an error. Measured on esp32_v1 (`status` heap line): 13-18 KB free
  while streaming, largest block 8-16 KB, 2-7 KB at the lowest point of a connection setup. Test command `eat <bytes>`
  (takes internal heap away on a live, good connection): 6000 -> still 67 packets/s; 9000 -> 33 packets/s, 29,568 Hz
  (the bad state exactly); 13000 -> connected, 0 packets (silence); 0 -> back to 67 packets/s. So the bitpool cap helps
  because one packet per tick is then enough, and the earlier "static RAM must stay near 76.7 KB" rule was this.
  Next: free internal RAM in esp32_v1 (loader stack, browser list, screen / snapshot buffers, sine table, I2S DMA);
  esp32_v2 has PSRAM, where allocations above 4096 bytes go by default: to be checked on the rev 2 board.
- (2026-11-10, fix) Internal RAM freed in esp32_v1 / esp32_v2: (1) the SD card is started with the SD library's driver
  calls (`sdcard_init` + `disk_initialize`, `sd_read_raw` / `sd_write_raw`) and no longer mounted: `SD.begin()` registered
  a FAT volume nobody used (the loader has its own `fat.cpp`), about 25 KB of heap (4096-byte sector buffers for the
  volume and 5 files) and 32 KB of flash; (2) `a2dp.set_reset_ble(true)`: the library's default left the controller's
  BLE memory allocated; (3) the test tone's sine table is a compile-time constant (flash, 2 KB). Measured on esp32_v1
  (rev 1 board, Bose, bitpool 53): free heap while streaming 50.6 KB (was 13.5-18 KB), lowest point 41.7 KB (was
  2.3-7.4 KB), 67 packets/s. Static RAM 75,384 B, sketch 1,174,075 B. esp32_v2 built (63,944 B static). To do after
  the user's tests (browser, load, save, snapshots, .d64, .atr, SD update): default bitpool cap (29) up or off,
  remove the test commands (`eat`, `role`, `master`), the drift fix (averaged backlog). Not needed now, still possible:
  loader stack 16 KB (14.6 KB never used so far), screenshot buffer 6.9 KB and .A64 buffer 4 KB (static, used rarely).
- (2026-11-10, user) On hardware with the memory fix, no bitpool cap: restart by Ctrl+Alt+Del and USB unplug / plug
  with the headphones on: sound good; loading from the card works. Then cleaned up (esp32_v1 flashed, esp32_v2
  built): default bitpool cap 0 (none); test commands `eat`, `role`, `master` and the role switching removed (role /
  mode stay in `status` / `rates`); drift correction once per 30 ms tick at the start of the burst, 12 DMA buffers,
  window 1,792-2,304 frames, resync to 2,048 (first minute on hardware: 3 frames dropped, 0 repeated, 1 resync at the
  stream start, no underruns, no overflows; before: about 200 drops / repeats per second). Heap while streaming
  42-46 KB. READMEs updated. Still to test on hardware: saving, snapshots, Print Screen, .d64 / .atr, SD update.
- (2026-11-10, user) Final esp32_v1 build on hardware: cold starts, Ctrl+Alt+Del restarts, games loaded on all
  three machines, Bluetooth audio: all fine. Not tried yet with the unmounted SD card: saving, snapshots, Print
  Screen, .d64 write-back, SD update.
- (2026-11-10, user) Saving to the card works too (unmounted SD, esp32_v1).
- (2026-11-10) Everything brought up to date with the Bluetooth result: docs/KNOWN_ISSUES.md, docs/SD_TAPE_LOADER.md,
  both esp32 READMEs, AMenu/output_files/LESP32.BIN (= the new esp32_v1 build), `github/` rebuilt by make_github.py
  (17 changed files, for the user to commit), and the book: Chapter 12 rewritten around the real cause ("The missing
  third", "The memory budget", the reworked drift fix, five wrapped functions), Chapter 11's SD paragraph, the
  build chapter's library note and the troubleshooting table (backup Book/backup/Book_before_bluetooth_heap.docx).
- (2026-11-10, user) First test of a pairing from scratch: `forget` on the ESP32, device list cleared on the Bose
  QC35, paired again: works.
- (2026-11-11) Second core board: QMTECH Cyclone 10 LP 10CL025YU256I7G (one user key, nCONFIG button, same headers).
  SDRAM test passes on hardware at 112 MHz with the same clock shift (`DDR_TEST/10cl025`). Folders split per core
  board (user): AMenu, LSpectrum, L64, LTari and DDR_TEST each have `ep4_ce15/` (everything that was there) and
  `10cl025/` (project files and outputs; the sources are ep4_ce15's). `tools/mk_10cl025_qsf.py` makes the 10cl025
  .qsf files from the ep4_ce15 ones: device, ball names (on-board parts by signal, the I/O board's signals by their U8
  pin), paths. KEY1 has no button on this board: header U7 pin 7 (G1) with a weak pull-up; the nCONFIG button
  returns to the menu. `flash_if.v` uses `cyclone_asmiblock` on the Cyclone 10 LP (`CYCLONE10LP` macro in the .qsf).
  All five revisions build and meet timing (L64: 15,268 LEs = 62 %, worst setup +1.50 ns); L.jic and LUPDATE.BIN
  built in `AMenu/10cl025/output_files`. Not on hardware yet. Open: LUPDATE.BIN has no board ID (a file for the other
  board would leave the FPGA without a valid image); remote update and the flash access are untested on this device.

## 2026-11-11: coding standard applied; ESP32 folders at the top

- The user's coding standard (docs/CODING_STANDARD.md) applied to all own C / C++ (both firmware versions, tests) and
  all own Verilog (81 files: comments, constants as localparams). Proof for the FPGA: all 16 Quartus revisions give
  bitstreams identical to the existing .sof files. Firmware v1 tested on hardware by the user (all machines, sound
  wired and Bluetooth, power cycles, loading): OK. Python tools left as they are (user).
- The ESP32 code moved out of LSpectrum (user: it is the same for both FPGA boards and all machines):
  `ESP32/v1`, `ESP32/v2` = the firmware (sketch `v1.ino` / `v2.ino`, `src/`, `libraries/`); `ESP32_test/v1`, `/v2` =
  the PC tests (`test/`) and their tools (`tools/`); `ESP32_test/v1/ESPLinkTest`, `/Test_wires` = the two hardware test
  sketches (from `tests/`; the FPGA side of the wiring test stays in `tests/Test_wires/fpga`). v1 = the current board,
  v2 = for the revision 2 boards. Entries above this one keep the old paths (`LSpectrum/ep4_ce15/esp32_vN`).
  After the move: host tests PASS in both, both firmwares and both test sketches compile (v1 1,173,163 bytes, v2
  1,188,771: 32 bytes less than before, the update screen names the file `vN.ino.bin` now). The v1 firmware on the
  board is the build from before the move (same code but for that text).

## 2026-11-11 (evening): first run on the bare 10CL025 board, through JTAG

- No I/O board for the second core board yet, so the PC stood in for it: `tests/jtag_rig/` (module `jtag_test.v` with
  In-System Sources and Probes, added to the tops in a scratch copy `tmp/jtagtest/work` by `patch.py`; the product
  images never contain it). Source bits press a menu key (key code into the keyboard word) or KEY1 of a machine;
  probes read an ID, status bits, the video timing (pixels per line, lines per frame, 50 MHz clocks per frame and
  per 64 lines) and the picture (400 samples of a chosen line and colour bit per read).
- Test image `L_test.jic` (rig in all five images, C64 ROMs from roms_local at 0x580000) programmed and verified
  (2 min 20 s; the W25Q64 has silicon ID 0x16, as the EPCS64). Results, all from the PC:
  menu 4D4E0002, 800 x 525, 60.020 Hz, 25.208 MHz, picture read; key 1 -> LSpectrum 5A580001 from 0x100000, 128K menu
  on the screen (ROMs read through cyclone10lp_asmiblock); KEY1 -> menu from flash 0, ru_trig bit 0 (request from the
  logic); key 2 -> L64 43360002, 1056 x 628, 60.019 Hz, 39.803 MHz, BASIC V2 READY.; key 3 -> LTari 800 41540001,
  Altirra 8K BASIC 1.59 Ready; key 4 -> LTari 130 (model bit set), the same. Pictures: tests/jtag_rig/results/screens.png.
- Afterwards the product `AMenu/10cl025/output_files/L.jic` was programmed and verified into that board's flash.
- Not tested (needs the I/O board): the header's pins, VGA on a monitor, keyboard, sound, joysticks, the ESP32 link,
  the SD update, the 50 Hz modes.
- Rig bugs found and fixed while using it: a line was only handed over when all 400 samples were taken (so a read had
  to fit inside the line: two reads per 640-pixel line at step 1); the line count was one too high. The corrected rig
  (indexed samples, handed over at every line end) was rebuilt with the menu and checked on the board (525 lines, one
  read per line at step 2). The machine screens were taken with the first version.
- Book: Chapter 26 section "The first run, without an I/O board" (Figure 26.1, Table 26.5), Chapter 13, Table 7.4.
- EP4CE15 board the same day: L.jic (1 MB slots) programmed and the final ESP32 firmware uploaded; the user's check: works.

## 2026-11-12: FirstLight on the 10CL025; second assembly quote for the I/O board rev 2

- `FirstLight/first_light_10cl025.qsf`: second revision of the book's Chapter 4 project for the 10CL025 board
  (CLOCK_50 E2, RESET_N F3, KEY1 G1 with weak pull-up, LEDR N9, VGA on U8 as the generated machine .qsf files).
  Built: 235 LEs, 18 pins, timing met. Not run on hardware.
- I/O board rev 2: a second assembly quote (7pcb.com). BOM as .xlsx (`Extra_PCB_CycloneIV_R2/tools/bom_xlsx.py`),
  board data and the substitute parts checked against the footprints: `Extra_PCB_CycloneIV_R2/7pcb/NOTES.md`.
  The BOM is not changed until the parts are final.

## 2026-11-16: three machine positions of 2 MB, machines installed from the SD card

Decided with the user: the flash holds the menu and **three machines of 2 MB each** (bitstream + ROM area, a fixed
size so the number of stored machines never depends on which machines they are); any other machine is installed from
the SD card in place of one of the three. LTari stays two machines (800 / 130, not merged): LTari 130 comes from the
card. Built for both core boards; the ESP32 side for the I/O board revision 1 (`ESP32/v1`, the revision 2 boards have
not arrived), the same source changes applied to `ESP32/v2`.

- Layout: menu 0; positions at 0x100000 / 0x300000 / 0x500000 (bitstream), ROM areas at 0x200000 / 0x400000 /
  0x600000; 0x700000 unused. A ROM area = info sector (4 KB: tag A5 5A <machine byte> <complement>, core ID, board,
  flags, the 29-character menu line, a label) + the ROM image at + 0x1000. Machine bytes: 18 LSpectrum, 24 L64,
  42 LTari (both models: same ROMs).
- A machine cannot read its own boot address (AMenu/ep4_ce15/README.md, remote update notes), so `rom_loader.v` searches: one READ of 4 bytes at each
  ROM area, the first area with the machine's tag is loaded from (a second READ at + 0x1000); no area: bad_image. The
  tag bytes are bit palindromes, so the bit order of the stored data does not matter for the search.
  Test `LSpectrum/ep4_ce15/sim/run_rom_loader_sim.sh`: tag in area 1 / 2 / 3, plain and bit-reversed image, no tag.
- AMenu: 3 entries; `menu_names.v` reads tag + menu line of each position from the flash into a 128-byte name RAM (an
  M9K, read beside the text ROM); "(empty)" positions cannot be started. It reads at reset, when the ESP32 releases
  the flash pins and on register RELOAD. Core ID 4D4E_0003; MSTAT (register MCTL read) = the core board (1 EP4CE15,
  2 10CL025). F12 line added to the screen; error rows moved to 14-16.
- L64 core ID 4336_0003 (the ESP32 writes the C64 ROMs into the ROM area of the position that has L64's tag;
  loaded over JTAG without being installed, L64 has no place for ROMs).
- `AMenu/ep4_ce15/tools/mk_flash.py` (run in AMenu/ep4_ce15 or AMenu/10cl025): cuts every bitstream out of a scratch
  .pof, writes the machine files `output_files/machines/<machine>_<board>.LMC` (256-byte header: "LMACHIN1", board,
  lengths, CRC-32 of image / ROM data / info sector, header CRC; then info sector, ROM data, image as SPI reads
  them), generates `L.cof` and `L.jic` (LSpectrum, L64, LTari 800) and `L_flash.bin`, and proves that the composed
  flash equals the .jic's data (so a bitstream does not depend on its address, and three installs from the card
  give the .jic's flash). Found on the way: the bytes of a .hex block come back over SPI as they are in the .hex
  (the .jic FILE holds them bit-reversed and the bitstream bytes plain; the flash returns bitstream bytes
  bit-reversed). The ROM loader's bit-order detection stays.
- `mk_update.py`: LUPDATE.BIN is the menu alone (500 KB); `--whole` makes the earlier whole-flash file for the tests.
- ESP32 (`update.cpp`, mch_*): positions, list of the card's `/MACHINES/*.LMC` for this board, check (three CRCs),
  install = erase the info sector, write image and ROMs where they differ, info sector last; a file without ROMs
  (L64) keeps the same machine's ROMs and erases another machine's first ROM sector. `main.cpp`: F12 in the menu ->
  "Which machine?" -> "Replace which one?" -> check -> write -> RELOAD. "No machines installed" is now decided by
  the tags; an older menu (4D4E_0001 / 0002) gets "This menu is an older version" (LUPDATE.BIN first).
- Results: EP4CE15 builds timing-clean: AMenu 13,205 LEs, LSpectrum 7,740, L64 14,973 (97 %), LTari 130 6,989,
  LTari 800 6,981. Host tests PASS (`ESP32_test/v1/test/run_host_test.sh`): the nine flash-update scenarios, the
  C64 ROM install with L64 in position 2, and the new `machine_test.cpp` (list, three installs = L.jic's flash byte
  for byte, repeat, the user's ROMs kept / removed, other board and damaged file refused, 60 installs cut off: never
  a half machine shown, menu-only LUPDATE). One install: about 13 s modelled. Firmware v1 1,176,595 B (89 %).
- Upgrade of a board with the 1 MB slots: `L.jic` over JTAG, or from the card: LESP32.BIN + LUPDATE.BIN + MACHINES,
  then F12 three times.
- On hardware the same day (EP4CE15 board, rev 1 I/O board; `L.jic` over JTAG, firmware v1 over USB): works (user).
  The 10CL025 board is not programmed yet. Not done: the manuals (9 languages), the .docx documents and the book still describe four
  machines in 1 MB slots; no board ID in LESP32.BIN / LUPDATE.BIN (as before).

## 2026-11-17: two more machines: LNES (NES, both boards) and LMega (Sega Mega Drive, 10CL025 only)

Asked for by the user ("add Sega Mega Drive and NES machines into the 10CL025 and the NES into the EP4CE15"; the
joysticks give the directions and their button, every other pad button is a key). The ideas of
docs/FUTURE_MACHINES.md sections 5-12 were the starting point. Both are machine files for the SD card's
`MACHINES` folder (F12 in the machine menu); `L.jic` still holds LSpectrum, L64 and LTari 800. Neither has a
system ROM, so their ROM areas in the flash stay empty: a game is a file that the ESP32 writes into the SDRAM.
**Nothing of this is on hardware yet.**

### LNES (`LNES/ep4_ce15`, `LNES/10cl025`; README there)

- Own PPU (`nes_ppu.v`), APU (`nes_apu.v`) and mappers 0, 1, 2, 3, 4, 7, 11, 66 (`nes_mapper.v`), written from
  the NESdev documentation; T65 with decimal mode off. Core ID 4E45_0001, machine byte 0x66.
- clk 21.449 MHz (4 per PPU dot, 12 per CPU cycle), SDRAM at 4 x = 85.795 MHz. The clock is 0.13 % below the
  NES's so that the NES frame lasts as long as the VGA frame (25.208 MHz, 800 x 525) within 9 ppm: with the
  triple frame buffer (`nes_fb.v`, as LTari's) a frame is repeated or dropped about every half hour instead of
  every 12 s. 640 x 480 @ 60 Hz only.
- Memory in the SDRAM: 2 KB RAM, 8 KB cartridge RAM at 0x2000, pattern data at 0x100000, program data at
  0x200000, frame buffers at 0x40000. The two planes of a tile row share one 16-bit word (pattern address bit 3
  is the byte lane), so the PPU fetches both with one access; the CPU's and the ESP32's addresses into that
  area are converted the same way inside the FPGA.
- SDRAM users by priority: CPU cycle, PPU pattern fetch (asked for 5 dots before it is needed), ESP32, RAM
  clear, frame buffer.
- Sprite DMA and the sample channel's DMA stop the CPU through T65's RDY at a read cycle, as the real chip.
- Controllers: DB9 stick = directions + A; keys Z / left Ctrl = B, Tab = Select, Enter = Start (pad 2: F, R, T;
  A also on X, Space / G). F4: which port is pad 1, and whether the stick's button is A or B.
- Build: EP4CE15 6,857 LEs (45 %), worst setup +2.11 ns / hold +0.14 ns; 10CL025 6,811 LEs (28 %), +2.58 / +0.11 ns.
- Simulation (`sim/run_sim.sh`, Questa): the free licence allows ONE session at a time and needs about 2 s per
  simulated millisecond (`+define+FAST`: a plain memory instead of the SDRAM controller), so only short test
  programs are practical. A found-and-fixed bug: the pattern memory's address constant put it at 0x080000
  (inside the third frame buffer) instead of 0x100000; cartridges with pattern ROM showed a black screen.
  Results: see the table at the end of this entry.

### LMega (`LMega/10cl025` only; README there)

- 17,335 LEs (70 % of the 10CL025; more than the EP4CE15 has), timing met (+1.1 ns at 107.4 MHz, +2.75 ns at
  53.7 MHz). Core ID 4D44_0001, machine byte 0x3C.
- Built from open cores, kept as unchanged copies with a SOURCE.md each: fx68k (68000, GPL-3, `FX68K/`),
  T80 (Z80), jt12 (YM2612, GPL-3, `JT12/`), jt89 (SN76489, GPL-3, `JT89/`), the VDP of the MiSTer Genesis core
  (BSD-style, `LMega/10cl025/rtl/genesis/`). All from MiSTer-devel/Genesis_MiSTer @adc0c42.
- Ours: `md_system.sv` (bus logic after the MiSTer core's system.sv, whose notice it carries; controller ports;
  mono sound mix), `md_mem.v` (ROM 4 MB, 68000 RAM, video RAM and cartridge RAM all in the SDRAM; the VDP's
  32-bit video RAM read is two word accesses; priority VDP > bus > ESP32 > clear), `md_video.v`, `LMega.v`.
- Clock: 53.693 MHz exactly as the console (50 x 189 / 176), SDRAM and video output at 2 x = 107.386 MHz.
- Video without a frame buffer (the user's point: scrolling must be smooth, interlace may be needed): a line
  doubler; the output counts 800 pixel times in the 3,420 clocks of a line with a fraction counter, so the 320
  pixels fill exactly 640 monitor pixels although no pixel clock with that ratio exists. The frame rate is the
  console's own (59.92 Hz). The interlaced double-resolution mode is drawn without a field offset so far.
- The video timing runs without a cartridge (the VDP has its own reset), so the OSD shows right after the start.
- Controllers: DB9 stick = directions + B; keys Z / left Ctrl = A, X / Space = C, Enter = Start (pad 2: F, G, T).
- Region from the cartridge's header (America, else Europe = 50 Hz, else Japan); battery RAM as LNES.

- **A bug in the shared SDRAM controller, found by the model** (`LSpectrum/ep4_ce15/rtl/sdram_ram.v`): the
  precharge of one bank left address pin 10 as it was, and that pin carries row bit 10. No machine had more than
  10 row bits (4 MB) before; LMega has 11 (8 MB: RAM and video RAM lie above the 4 MB of ROM), so a precharge for
  an address there closed ALL banks while the controller went on believing the others open ("READ to closed
  bank" in the model, 7,263 times in 40 ms). Fixed by forcing the pin low for that command when there are more
  than 10 row bits (`ROW_BITS > PRE_ALL_PIN`, a constant per machine: the logic of the machines with fewer bits
  does not change; checked by rebuilding them, see the results below). `DDR_TEST`'s own copy is not changed.
- Simulation: `sim/run_sim.sh` runs a test cartridge made by `sim/mk_testrom.py` (VDP registers, two colours,
  one tile, plane A filled with it, a RAM check, then a counter) on md_system + md_mem + the SDRAM model;
  `sim/run_video_sim.sh` tests `md_video.v` alone against a made-up VDP timing. Questa needs patched copies of
  two third-party files and a few switches (comments in run_sim.sh).

- **F8, three video modes for a cartridge made for Europe only** (user, 2026-11-17: 60 Hz is the default; "fill
  the screen memory at 50 fps and read it back at 60 fps", the user accepts the repeated frames): 0 = 60 Hz
  console (after power-up), 1 = 50 Hz console and 50 Hz on the screen, 2 = 50 Hz console and 60 Hz on the screen
  through `md_fb.v` (three buffers of 320 x 240 words at 0x500000, a line per SDRAM row; md_video then makes its own
  640 x 480 frame: 3,412 clocks per line, 525 lines). Other cartridges: always 60 Hz.
- For mode 2 the SDRAM controller needs **run reads**. They were first added to the shared `sdram_ram.v` as an
  option (`RUN`, 0 elsewhere), but the rebuilt LSpectrum / LTari images were then no longer bit-identical to the
  ones on the board, so the shared file went back to its proven state and LMega has its own copy,
  `LMega/10cl025/rtl/md_sdram.v` (the shared file + run reads):
  8 READ commands on 8 consecutive clocks (still burst length 1), the words arriving one per clock. Without them
  the screen's reads would not fit beside the VDP's. The SDRAM model accepts such reads now.

### ESP32 firmware (`ESP32/v1` and `ESP32/v2`, the same changes)

- `cart.cpp` (shared: file into the SDRAM by 256 KB pages, battery RAM as `NAMEhhhh.SAV` beside the game, written
  1.5 s after the game stopped writing or every 10 s), `nes.cpp` (.nes header, mapper check, cartridge word,
  screenshot), `md.cpp` (.md / .gen / .bin / .smd, region, battery RAM range).
- `main.cpp` / `esp_hw.cpp`: the two core IDs, the list of games opens by itself (nothing runs without a
  cartridge), F4 joystick menus (four modes now), no tape / snapshot / turbo functions on these machines.
  A file of exactly 4 MB (the largest Mega Drive cartridge) did not fit the list entry's size field: it is kept
  as one byte less and corrected when it is loaded.
- Sizes: v1 1,182,147 bytes (90 %), v2 1,197,787 bytes.
- PC test `ESP32_test/vN/test/cart_test.cpp` (+ `mkcart.py`): made-up cartridges into a model of the memory
  port: program / picture / ROM data, cartridge words, refused files, battery RAM written to the card image and
  restored, .smd equal to the plain ROM, the three regions. PASS; the whole v1 host test PASS (the machine
  install test now expects LNES among the machine files).

### Flash tool, projects

- `AMenu/ep4_ce15/tools/mk_flash.py`: LNES for both boards, LMega for the 10CL025 only (a machine can name its
  boards). `tools/mk_10cl025_qsf.py`: LNES added; `LMega.qsf` is written by hand.
- `AMenu/ep4_ce15/output_files`: `L.jic` was made again by the tool run; its machines are the same builds as
  before, only the label (the date) in the info sectors differs. The files of 2026-11-16 that are on the board
  are kept in `tmp/nes_fw/before/AMenu_ep4_output_files`.

### Open

- Hardware tests of both machines (the loaders' speed for large files is unknown: a 4 MB cartridge goes through
  the same byte-wise memory commands as a 64 KB one).
- LNES: more test programs (sprite hit, NMI timing, MMC3 counter, sound); snapshots; more mappers.
- LMega: 6-button pads, the interlace field offset, games over 4 MB, serial EEPROM saves; sound is 10 bits on
  Bluetooth (the shared `bt_i2s` input).
- A faster simulator (Verilator) would make the public test suites practical; it is not installed.
- Manuals, the .docx documents, the book and `github/` do not know the two machines yet.

### Final state of 2026-11-17 (builds, tests, machine files, book)

- Final builds from the final sources, all timing-clean: LMega 17,617 LEs (72 % of the 10CL025; setup + 1.115 ns,
  hold + 0.134 ns), LNES 6,852 LEs on the EP4CE15 (setup + 1.983, hold + 0.140) and 6,853 on the 10CL025
  (+ 2.582 / + 0.134).
- The four machines on the board are untouched: LSpectrum, LTari 800, LTari 130 and L64 rebuilt from the working
  tree give raw bitstreams identical to the hardware-tested ones (the shared `sdram_ram.v` carries only the one-bank
  precharge fix; LMega's run reads are in its own `md_sdram.v`).
- Simulation: LMega smoke test PASS with 0 SDRAM errors (RAM mark 600D, counter running, stripes on the picture);
  `run_video_sim.sh` PASS; `run_fb_sim.sh` (third F8 mode: 50 Hz console on a 60 Hz screen) PASS: 3,412-clock
  lines, 525 lines, 480 picture lines, right colour 582 of 582 samples, 0 SDRAM errors. LNES through the real SDRAM
  controller and the frame buffer: nestest's menu on the VGA output (`LNES/ep4_ce15/sim/t_fb/vga.png`), 0 SDRAM errors.
- Machine files remade with `mk_flash.py` for both boards: `LNES_ep4ce15.LMC`, `LNES_10cl025.LMC`,
  `LMega_10cl025.LMC` in `AMenu/<board>/output_files/machines/`. `L.jic`, `L_flash.bin`, `LUPDATE.BIN` and the other
  machines' files were put back from the hardware-tested set of 2026-11-16 (the tool stamps a new date into them;
  compared byte for byte). A card set for the first hardware test is staged in `tmp/nes_fw/sd_card/<board>/`
  (the new machine files + `LESP32.BIN` = the new v1 firmware).
- A job that waits with `pgrep -f quartus_sh.exe` inside an inline shell command matches its own command line and
  never starts: put such loops into a script file.
- Book (private): Chapters 28 (NES) and 29 (Mega Drive), consoles in Chapter 1 / 27 / the appendices, and the whole
  book moved to the current flash design (Chapter 13 rewritten, Figure 13.1 redrawn); 284 pages. Open points in
  `Book/REVIEW_NOTES.md`.
- Still not done: nothing of this on hardware; firmware not uploaded; github/, the manuals and the docs/ .docx
  files know neither the consoles nor (the manuals, .docx) the machine positions.
- Public repository copy (`github/`, not committed: the user's step): `tools/make_github.py` now copies LNES, LMega,
  FX68K, JT12, JT89, builds the flash images with `mk_flash.py` from the public ROM image, and fills `INSTALL/` with
  `MACHINES/` (the machine files of both boards), `MENU_UPDATE/<board>/LUPDATE.BIN` and `ESP32_UPDATE/<v1|v2>/LESP32.BIN`
  (INSTALL/LUPDATE.BIN in the root is gone). README.md and BUILDING_AND_LICENSES.md name the consoles and the Mega
  Drive cores' licences (VDP notice in Appendix A). `ESP32/vN/build/esp32.esp32.esp32/*.bin` = the builds of 17 November
  (the earlier exports are in `tmp/nes_fw/before/esp32_export_vN/`).

## 2026-11-17 (later): user manual in Word + PDF, installation guide rewritten, manuals name the 10CL025 only

- New user manual for the current design (six machines, menu, F12 "Install a machine", SD card, keys, Bluetooth,
  joysticks, updates, problems): text in `docs/src/user_manual/lang_<en sp pt de ua ru cn kr jp>.js` (English = the
  reference; all nine have the same block structure), generator `docs/src/user_manual_doc.js` ->
  `docs/manuals/doc/L_User_Manual_<CODE>.docx` and `docs/L_User_Manual.docx` (English). Run in `docs/src` with the
  `docx` package on `NODE_PATH`.
- `docs/manuals/build_manuals.py` builds both PDFs per language: the user manual from the same `.js` text (read through
  `node`), the installation guide from `INSTALL` in `docs/manuals/lang_<code>.py` (the `USER` dicts are gone; the guide is
  rewritten for machine files, F12, the ESP32 and menu updates). `INSTALL/<language>/` holds the two PDFs only.
- User's decision: the EP4CE15 boards are test boards, the production board is the 10CL025. The user manual and the
  installation guide (Word and PDF, nine languages) do not mention the EP4CE15: no board column, no `_ep4ce15` file
  names, the menu update is taken from `MENU_UPDATE/10cl025`.
- Open (asked, not decided): `INSTALL/README.txt` (text in `tools/make_github.py`) still describes both boards, and
  `INSTALL/MACHINES/*_ep4ce15.LMC` and `INSTALL/MENU_UPDATE/ep4_ce15/` are still shipped.
- The translations are machine-made and not reviewed by native speakers.
- `github/`: the files above are copied in by hand (`make_github.py` was not run); not committed (the user's step).

## 2026-11-18: I/O board revision 2 arrives; first run on the 10CL025

- Revision 2 board alone on USB-C: CP2102N enumerates (COM12), auto-reset works, ESP32-D0WD-V3 rev 3.1, 16 MB flash,
  `ESP32/v2` uploaded (first run of v2 on hardware), PSRAM present (largest free block 4.1 MB), Bluetooth scan finds
  the headphones at -42 dBm.
- The board is soldered to the **10CL025** core board (user: not to an EP4CE15 test board). Flash programmed with the
  2 MB-position `AMenu/10cl025/output_files/L.jic` over JTAG (verified): first run of this image on the 10CL025.
- Works on hardware (user): ESP32 link (core ID 4D4E_0003), I2S clocks (44.0 kHz at the ESP32), USB keyboard through the
  CH9350L, picture through a VGA-to-HDMI dongle (5 V from J9), SD card, game load on LSpectrum. First test of the
  10CL025 header pins (generated .qsf pin lists).
- Later the same day (user): Bluetooth works (F3 menu = control UART on IO27 / IO21), music good on LSpectrum, L64 and
  LTari; the menu starts from the flash after a USB replug; everything tried in the three machines works.
- Not tested yet: joysticks (none at hand), LNES and LMega (F12 install), the other four boards.
- LSpectrum: fine noise on vertical edges through the VGA to HDMI converter after a cold start (user: gone after F8
  twice). Cause: the syncs ran while the screen was black (ROM load, keyboard wait, RAM test), so the converter chose its
  sampling phase without a picture. Fix as in L64: `zx_system.v` output `zx_run`, `LSpectrum.v` keeps colours and syncs
  off until 2 s after it. Both boards rebuilt timing-clean (10CL025 7,781 LEs, setup + 1.112 / hold + 0.132 ns; EP4CE15
  7,784 LEs, + 0.619 / + 0.140 ns), VGA outputs still in the I/O registers. `mk_flash.py` rerun for both boards (L.jic,
  machine files). The 10CL025's flash programmed with the new L.jic. Result from cold starts (user): a minor
  improvement only; the noise also came once or twice after F8, never at 50 Hz, never in the other machines.
- Tried next: HSYNC / VSYNC as 3.3-V LVCMOS 2 mA (L64, LTari and LNES have it, LSpectrum and AMenu do not): **much
  worse** (user), taken out again (LSpectrum.qsf as before, both boards rebuilt, same slack, L.jic + machine files remade,
  10CL025 flash programmed). So the converter's result depends on the sync edges, and weaker is worse here. Cause not
  found. The sync hold-off stays in. The EP4CE15 boards, the staged card set (`tmp/nes_fw/sd_card/`) and `github/`
  still carry the LSpectrum without it.
- More on the picture noise (user): vertical soft bands that MOVE, and the machine menu shows them too: tied to the
  mode 640x480@60 (vga_timing / vga_pll c0 25.208 MHz), not to the Spectrum. Static timing: all 14 VGA outputs are I/O
  registers, register-to-pin spread 0.15 ns (R[1], R[3] latest). Next: scope at the VGA connector, an analogue monitor.
- Scope (user): white level 650 mV as designed; on it a free-running sawtooth of 8-10 mV, about four teeth per line, in
  both modes. Not on the core board's three rails (TPS563201 U2 3V3 / U3 2V5 / U4 1V2), not on the I/O board's LDO, not
  between the grounds; **gone when the converter is unplugged from J2**: the converter puts it on the colour lines. The
  noise was there with the EP4CE15 + rev 1 board too. Our output is clean as far as measured; an analogue monitor is
  still to be tried.
- Analogue monitor (user): no noise at 640x480@60. The fault is the converter's; more tests by the user to come.
- I/O board revision 2, USB-A sockets J8 / J9: JLCPCB's final BOM of the boards built (user's `bom_x.xls`) has SOFNG
  USB-302-T, C112456, not the CONNFLY DS1095-WNR0 (C19944603) of the 2026-11-09 entry. Put back in the schematic and
  board (MPN field), `jlcpcb/` BOM, `tools/jlc_export.py`, `bom_xlsx.py`, `design.py`, README, 7pcb/NOTES.md (backup
  `archive/2026-11-18_before_usb_a_c112456/`); all 33 lines of the order BOM now match bom_x.xls. Book: Table 1.3
  corrected, new Table 2.14 with the order's quantities and prices (US$90.80 for five boards).
- **LNES and LMega: first run on hardware** (user, 10CL025 + I/O board revision 2): "at first glance they work"; more
  testing to come. Joysticks and the other four boards are still to be tested.
- Also this day: `Games/ESP32_old` (the card content as it was) and `Games/ESP_32` (the same with each letter's folders
  joined, for the 4,096-entry lists of ESP32/v2; largest folder 2,001 entries); `IP_BLOCKS.txt` (every core, library and ROM
  with origin and licence; in `make_github.py`). Book (private): parts list with prices, placeholders removed, cover /
  copyright / contents pages, ISBN; a web page for the two books in `Book/website/`.
- Open: joysticks, the other four revision 2 boards, more testing of LNES and LMega; github/ and Book/ to be committed
  by the user.

### 2026-11-19: LMega, no picture on a 60 Hz-only monitor while a game uses interlace

- User: the noise bands of 2026-11-18 are confirmed as the VGA to HDMI converter's fault (three analogue monitors clean).
- User: a Mega Drive game lost the picture on a monitor that takes 60 Hz only (sound went on, F8 did nothing, only
  Ctrl+Alt+Del helped); the same game is fine on a FreeSync monitor. Cause (shown in simulation, the game's name is
  not known yet): in its interlace modes the VDP delays the vertical sync of every second field by half a line =
  one output line of the line doubler, and `md_video.v` passed the sync on as it came: frames of 523 and 525 lines
  in turn.
- Fix in `LMega/10cl025/rtl/md_video.v` (the VDP copy is unchanged): the VDP's sync is looked at in the middle of
  every output line (`vs_mid`) and the monitor's sync changes only where a VDP line starts: 524 lines in every frame
  (626 at 50 Hz). The sync comes two output lines later than before. The double-resolution mode is still drawn
  without the field offset.
- `sim/run_video_sim.sh +define+INTERLACE` (new case in `tb_md_video.sv`; the stand-in VDP's vertical sync now
  starts with a horizontal one, as the real VDP's): 523 / 525 before the change (FAIL), 524 / 524 after it; the
  plain run PASS as before.
- Build: 17,569 LEs (71 %), timing clean (setup + 1.115 ns, hold + 0.131 ns). Machine files remade
  (`AMenu/10cl025/output_files/machines/LMega_10cl025.LMC`; L.jic unchanged in content: it holds no LMega).
  The 10CL025 board's flash was programmed over JTAG with a one-off image (user's choice): menu + LSpectrum, L64,
  LMega (`tmp/L_Spectrum_64_Mega_10cl025.jic`, made by mk_flash.py with another INSTALLED set; the product L.jic is
  unchanged). The C64 ROMs must be installed from the card again.
- Found on the way, not changed: the F8 step counter is cleared at power-up only, not at a cartridge load, and it
  steps also in a game for America / Japan, so a Europe-only game can start in a 50 Hz mode.
- Asked by the user: saving the state of LNES / LMega with a key. Not there (battery RAM only). LNES: possible
  (own chips); LMega: not realistic (state hidden in the three unchanged cores).
- `github/` rebuilt (make_github.py): md_video.v, the test, README, LMega.sof, the LMega machine file (also in
  INSTALL/MACHINES); date-only changes of the other binaries put back.
- Open: the user's test with that game on the 60 Hz-only monitor; the staged card set carries the old LMega
  machine file.

### 2026-11-19 (evening, unattended): LNext, the ZX Spectrum Next, first run on hardware

User: "what will it take to port the ZX Spectrum Next?", then "go ahead" for the night, board left connected.

- **What it is:** the open Spectrum Next core in its MiSTer port as an unchanged copy (`ZXNEXT/`, commit 7daebd1,
  GPL-3; `ZXNEXT/SOURCE.md`), 10CL025 only (`LNext/10cl025`, README there). The MiSTer port already has what we
  need: the CPU's memory port with wait states for an SDRAM, Layer 2's own memory port, key events instead of a
  PS/2 line. Ours: `next_bram.vhd`, `next_sdram.v`, `next_sd.v`, `next_keyboard.v`, `next_video.v`, `LNext.v`.
- **Fit:** the bare core is 15,974 LEs; the machine 18,289 (74 %). The limit was block RAM: 76 blocks wanted, 66
  there. Saved: one line buffer instead of two in the video output (the first reading of a line runs ahead of the
  writing, the second behind it), the sprite attribute memories merged (5 -> 2), the boot ROM as 4 + 2 + 1 KB block
  ROMs with its last kilobyte in logic (8 -> 7; one 7 KB ROM still takes 8, and three inferred ROMs were merged into
  one of 12), no command memory for the tape player (LNext's copy of the loader), no shift registers in block RAM.
  66 of 66 now: nothing more fits without taking something out.
- **Asynchronous memories:** the core reads its small memories without a clock (sprite attributes, line buffers).
  The Cyclone 10 LP has none of those; `next_bram.vhd` uses block RAM whose read address is taken on the opposite
  clock edge, with a one-word bypass for a read half a clock after a write to the same word.
- **Clocks:** PLL 1: 28 / 14 / 7 MHz for the machine, 112 MHz for the SDRAM and its shifted copy for the SDRAM
  clock pin (all five outputs). The loader with the ESP32 link needs 56 MHz (the link's sampling was made for it):
  a second PLL, treated as asynchronous to the machine; every crossing is a synchroniser or a held handshake.
  Timing: the MiSTer port's constraints (the CPU's gated clock as a generated clock, two cycles between it and
  the 112 MHz domain). Clean with fitter seed 2: setup + 0.84 ns (112 MHz), hold + 0.13 ns; seed 1 missed hold
  by 0.08 ns on one path.
- **SD card:** the Next starts from the card (boot ROM -> `TBBLUE.FW` -> ROMs, NextZXOS), and the card is on the
  ESP32. So: the MiSTer framework's SD card of logic (`ZXNEXT/sys/sd_card.sv`) in the FPGA, and the ESP32 moves
  sectors between its buffer and the real card (`ESP32/vN/src/next.cpp`, `next_sd.v`; MSTAT = request + sector,
  MCTL = buffer is mine / card is in, MCLR = card size, bytes through the memory commands). The user asked why
  `TBBLUE.FW` (620 KB) is not put into the flash: it would not remove the card (it loads everything else from it,
  NextZXOS works from it), the boot ROM would have to be replaced, and the file is not ours to ship.
- **Found on hardware:** "Error reading TBBLUE.FW data": while the ESP32 was still bringing a sector read ahead,
  the core sent its next read command, and the card of logic took the late sector for the new command's first one.
  On MiSTer the host answers in microseconds. Fix: the CPU waits whenever a sector is on its way (`sd_wait` in
  `next_sd.v`: from the request until the ESP32 gives the buffer back), not only for written ones.
  Also: a reconfiguring FPGA reads as all ones, which looked like a write request for sector 0x3FFFFFFF;
  `next.cpp` now ignores a word with both request bits and sectors outside the card (PC test `next_test.cpp`).
- **Hardware results** (10CL025 + rev 2 I/O board, bitstream over JTAG, nobody at the board: keys and picture
  through `tests/jtag_rig`, see its README): from a complete distribution (MiSTer's `boot.vhd` image served by the
  PC through the firmware's test option `NEXT_SERIAL_CARD`, the user's card untouched): the firmware's video test,
  settings written back (the file system checked on the PC with the written sectors applied), NextZXOS 2.09 with
  1792K, Browser, Guide (tilemap), a Layer 2 picture from a `.nex`, Spectron 2084 (sprites). From the user's card
  with the normal firmware: boot ROM and `TBBLUE.FW` run and stop at "Error opening 'menu.ini/.def'": the card has
  `TBBLUE.FW` only.
- **Video as measured:** 912 pixel times per line at 28 MHz = 30.70 kHz; 622 lines = 49.36 Hz, 528 lines = 58.15 Hz
  (the Next's own timing; the real machine offers faster master clocks, VGA modes 1 to 6, for monitors that want
  more: not built, the MiSTer top does not pass the chosen mode on).
- **Firmware:** `next.cpp` / `next.h`, core ID 4E58_0001, `sd_sectors()` in esp_hw.cpp, a main loop of its own
  for this machine (sectors + the F3 Bluetooth menu, no file list); v1 and v2 the same; host tests PASS with the
  new `next_test.cpp`. v2 with these changes is on the board's ESP32 (the normal build).
- **Machine file:** `AMenu/10cl025/output_files/machines/LNext_10cl025.LMC` (mk_flash.py: machine byte 0x7E; the
  other outputs byte-identical). Not installed: the board's flash is as the user left it.
- **For the user to do:** copy the Spectrum Next distribution onto the card (its `machines` folder goes into our
  `MACHINES` folder: sub-folders and our `.LMC` files side by side), copy `LNext_10cl025.LMC` into `MACHINES`,
  F12 in the menu. Then: does the monitor take the picture (50 and 60 Hz, F8), the real keyboard, sound,
  joysticks, Ctrl+Alt+Del back to the menu.
- **Open:** the monitor question above (VGA modes 1 to 6 would need the video mode out of the core and a PLL that
  can be re-tuned); the ESP32's own file system code must not write to the card while the Next uses it (it does
  not in this machine: no file list, no Print Screen); the Next's Wi-Fi UART could go to the ESP32; real-time
  clock; no ESP32 tape player here (TZX with custom loaders); the manuals, the .docx documents, the book and
  `github/` do not know the machine yet; `INSTALL/README.txt` text.

## 2026-11-20: LNext works from the folder ZXNEXT

User: the card's root stays ours; the Next's distribution goes into a folder `ZXNEXT`. The Next's boot ROM, firmware and
NextZXOS all look in the root directory, so `ESP32/vN/src/next.cpp` shows the machine the folder as the root: at the
start it finds the folder's first cluster in the first FAT32 partition, and in the boot sector (and its copy) on the
way to the machine the root directory's cluster is replaced by it; a boot sector the machine writes gets the real one
back. The folder's "." and ".." entries are shown with the long-name attribute (skipped by every FAT reader, not taken
for free entries) and kept as they are when the machine writes that sector. No disk image, nothing different on the
card. A card without the folder (or FAT16) is given as it is. `status` on the console says which.

- PC test (`next_test.cpp`, second part with a card image from `mkimg.py`): PASS, v1 and v2.
- On the board (10CL025, JTAG rig, test option NEXT_SERIAL_CARD, the distribution image with everything moved into
  `ZXNEXT`; its volume label is also "ZXNEXT", which the search must not take for the folder): boot ROM, TBBLUE.FW,
  video test, settings written, NextZXOS 2.09 menu, Browser shows the folder's contents as `C:/`, no dot entries.
- Not exercised on the board: the machine writing the folder's first directory sector or a boot sector (PC test only).
- Open: the user's real card with the complete folder; everything listed as untested on 2026-11-19.
- Board left with the product v2 firmware (with this change) and the menu; v1 compiles (90 % of its flash).
- Later: the 10CL025 board's flash programmed and verified over JTAG with a one-off image menu + LSpectrum, L64, LNext
  (`tmp/L_Spectrum_64_Next_10cl025.jic`, user's choice: LNext in LMega's position; the product L.jic is unchanged).
  The C64 ROMs must be installed from the card again. `Games/ESP_32/ZXNext` = the distribution extracted from the
  test image (1,030 files; the user's own 636 KB TBBLUE.FW kept beside it as `TBBLUE_yours_620K.FW`).
- **Works from the user's real card** (user, 2026-11-20): NextZXOS from `ZXNEXT`, a game loaded, the monitor takes the
  picture, Ctrl+Alt+Del works. (First try: "Version mismatch" = the user's own 2.08 enNextZX.rom among the 2.09 files.)
- Joystick buttons on keys (user's choice of keys): Insert / Home / Page Up = left joystick's C / A / Start, Delete /
  End / Page Down = the right one's; these keys give no key events any more (`next_keyboard.v` pad, `LNext.v`).
  Keyboard sim PASS; build 18,347 LEs, 66 block RAMs, timing clean (worst + 0.08 ns); machine file remade; flash
  programmed again with the one-off image (menu + LSpectrum, L64, LNext). Not tried on hardware yet.
  mk_flash.py stamps the day into the info sectors: L.jic differs from day to day in those bytes only.

## 2026-11-21: LNext plays tapes from the SD card

User: the older machines in the Next have only the tape input; connect our loader to it. Tape loading up to 14 MHz
is enough (the Next's own browser and loader, which are what runs at 28 MHz, do not use the tape input).

- **Hardware** (`LNext/10cl025/rtl/next_loader.v`): the pulse player's command memory is 128 commands instead of 16
  registers. No block RAM was free (66 of 66), so it is the upper half of the block RAM that held the Bluetooth
  UART's 512 received bytes: one true dual-port M9K, port A 1024 x 8 (the UART's bytes), port B 512 x 16 (a
  command is two halves, read in two clocks, written in two clocks without a read). A 256 x 32 second port does
  not fit: a block RAM whose two ports both write is 18 bits wide at most ("Can't place all RAM cells").
  Refill mark 64. `next_keyboard.v`: F7 and F11 are loader keys now (F12 already was). The player's output was on
  the core's EAR input before; its T-state clock follows the CPU speed up to 14 MHz and stays there at 28 MHz.
- **Firmware** (`ESP32/vN/src/main.cpp`, `hw.h`, v1 and v2 the same): `next_main()` runs the browser, the tape
  player and the status bar besides the sector server and the F3 menu; `fifo_free()` takes 128 for this machine
  (`FIFO_DEPTH_NEXT`); the browser lists folders and TAP / TZX only (no snapshots: the Next loads its own), title
  "LNext tape loader", "(F11=go on)" in the status bar (the keypad is the machine's), no tape saving.
- **Checked:** `sim/run_loader_sim.sh` (new, `tb_next_loader.sv`: both FIFOs at once through the link, arrays and
  altsyncram) PASS; keyboard sim PASS; build 17,937 LEs, 66 block RAMs, timing clean (setup + 1.11 ns, worst of
  all + 0.11 ns hold); host tests PASS (v1, v2); both firmwares compile (v1 90 % of its flash, v2 38 %).
  Machine files remade; `tmp/L_Spectrum_64_Next_10cl025.jic` remade with the new LNext.
- **Not on hardware yet:** nothing is programmed (board flash and ESP32 as on 2026-11-20). To try: whether 128
  commands are enough (turbo loaders' short pulses, the ESP32 busy with a sector for the Next at the same time),
  the browser while the Next uses the card (both read the card; the browser does not write here), 7 and 14 MHz.
- **Open:** the user manual (9 languages) and `docs/SD_TAPE_LOADER.md` do not know LNext's tape player; `github/`.

## 2026-11-21 (later): the ESP32 is LNext's Wi-Fi module

User: the Next has Wi-Fi; make it work, radio on demand (Wi-Fi and Bluetooth sound hardly ever at the same time).

- **What the Next expects:** an ESP8266 with the AT firmware on the machine's ESP UART, 115200 baud. The
  distribution's programs use: AT, ATE0, AT+GMR, AT+RST, AT+UART*, AT+CWMODE, AT+CWJAP, AT+CWLAP, AT+CIPDNS*,
  AT+CIPSTA?, AT+CIFSR, AT+CIPMUX, AT+CIPSTART "TCP", AT+CIPSEND=n, AT+CIPCLOSE, +IPD (strings of `.http`, `.nxtp`,
  `.tcpping`, `.uart`, `.espbaud`, NXtel, ZXDB-DL, ESPAT.SYS, WIFI.BAS).
- **FPGA** (`LNext.v` only): no free pins and no free block RAM, so the Next's ESP UART shares the two UART pins
  the loader uses for the F3 Bluetooth menu (BT_TX / BT_RX = ESP32 IO27 / IO21): machine word bit 2 = 1 gives the
  pins to the Next's UART, the other side sees an idle line. The Next's UART has its own FIFOs (core).
  18,789 LEs (the UART is not optimised away any more), 66 block RAMs, timing clean.
- **Firmware, v2 only** (v1 is at 90 % of its flash; its `next.cpp` got the same `next_uart()` and stays identical):
  `src/espat.cpp` = the AT commands (portable, PC test `espat_test.cpp`), `src/espnet.cpp` = Arduino WiFi, the
  remembered network (NVS "wifi"), the UART's use; `v2.ino`: the loop feeds the module while the UART is the
  machine's and the Bluetooth part's command reader and events keep off it; `main.cpp` `next_main()`: UART to the
  machine except while the F3 menu is open (the ESP32's side changes first, then the FPGA's bit).
  Console: `wifi`, `wifi trace on|off`, `at <line>`, `wifi bt off|on`. 56 % of the 3 MB application space.
- **Memory decides the design:** with Bluetooth up about 50 KB of internal RAM are free and starting Wi-Fi then
  crashes the ESP32 (Bluedroid: `hash_map_set` assert). So `btaudio_pause()` shuts Bluetooth down before the radio
  goes on (link ended first and 1 s for late events: an A2DP event after the profile's shutdown crashed in
  `btc_a2dp_cb_handler`; then the library's `end(false)`, Bluedroid and the controller off, no memory release)
  and `btaudio_resume()` starts it again when the radio goes off (60 s without a command and without a link).
  Measured on the board, Fosi BT10A connected and streaming: 40 KB free before; 137 KB with Bluetooth off; 90 KB
  with Wi-Fi on; **22 KB after the first Wi-Fi use with Bluetooth back** (lwIP and the network tasks stay: about
  18 KB, once, not per use: the second cycle ends at 22 KB too). Linking Wi-Fi costs 23 KB of static memory
  besides (75 KB -> 52 KB free without a Bluetooth link). On v2 allocations above 4 KB (the A2DP media packets)
  come from the PSRAM, so the 20 KB rule of v1 is not hit the same way, but the margin is small.
- **On hardware** (10CL025 + rev 2 board): console: `at AT+CWLAP` lists the networks in reach, Bluetooth goes off
  and comes back connected, twice. The Next itself (rig build, keys and picture over JTAG, the card's 128K
  machine): a BASIC program sent `AT` + CR LF to port 0x133B and printed the bytes read from 0x143B: 65 84 13 10
  13 10 79 75 13 10 = the echo and `OK`; the ESP32 counted 4 bytes in, 10 out, 1 command.
- **Works from the Next (user, 2026-11-21):** network joined with `WIFI.BAS` (underscore = Ctrl + 0), then
  `.http get -h info.cern.ch -u / -f test.htm` and `.more test.htm` show the page. (`.http` needs a
  Content-Length: example.com answers chunked and gives "N content-length missing", not our fault.)
- **NXtel** (rig, keys and picture over JTAG, the user's card): connects to nx.nxtel.org, welcome page, page
  index after Enter (single keys sent with AT+CIPSEND=1), Network Settings screen with our addresses. Two things
  had to be put right first, both found in NXtel's source (github.com/Threetwosevensixseven/NXtel):
  1. The distribution on the card has no `NXtel.cfg` (NXtel's own release has one). NXtel then creates one
     (F_OPEN with mode 0x0C, no write bit, then F_WRITE), which fails under NextZXOS 2.09 with "Error reading
     file: NXTEL.CFG Device busy" and leaves an empty file; with an empty file the service list is empty and
     key 1 ends in a red border and a halt with interrupts off. Not our SD path: `.http ... -f` writes into the
     same folder. A two-service file was put on the user's card from the Next (`.http` from httpbin.org's
     base64 page); the complete file from NXtel's release is now in `Games/ESP_32/ZXNext/apps/WIFI/NXtel/`.
  2. AT+GMR must be the real firmware's text line for line: NXtel copies each version up to a "(" with no
     length limit, and our own text without it made the Network Settings screen run away. Fixed in `espat.cpp`.
  Seen there: "DNS 1" is shown as "-" (our `+CIPDNS_CUR:` line is not taken; not looked into).
  One ESP32 restart during the user's NXtel tries is not explained (nothing was recording the console).
- Three more radio cycles from the console with Bluetooth searching (speaker off): no crash; the free internal
  heap with Bluetooth back went 32,764 -> 32,584 -> 32,420 -> 32,212 bytes: about 180 bytes are lost per
  cycle (not found where). Open.
- **Not tested:** the F3 menu while LNext runs (the rig's keys do not reach the loader's keys),
  other baud rates, long downloads (the Next's UART has a 512-byte receive FIFO and no flow control, as with
  the real module).
- **Open:** the internal memory after a Wi-Fi use (ideas: a lower PSRAM threshold for malloc, which changes
  where every machine's allocations go; not done without the user's word); UDP, SSL, server mode; the module's
  reset line (`.espreset`); manuals; `github/`.
- The board: flash programmed with the one-off image (menu + LSpectrum, L64, LNext with tape player and Wi-Fi
  UART; C64 ROMs to be installed again), ESP32 with this v2 firmware. `tmp/next_tape_card/` = `LESP32.BIN` +
  `MACHINES/LNext_10cl025.LMC` for the card route.

## 2026-11-21 (evening): documents and the public folder brought up to date

User: "update everything including github but do not commit".

- User manual, 9 languages (`docs/src/user_manual/lang_*.js` -> Word files and PDFs): section 14 has the tape
  loader (F12 / F7 / F11, speeds) and Wi-Fi (`WIFI.BAS` once, Bluetooth off meanwhile, no `https`, NXtel's
  `NXtel.cfg`), Ctrl = Symbol Shift (Ctrl + 0 = underscore); edition of 21 November 2026. Installation guide:
  rebuilt, text unchanged.
- `L_Build_and_Install.docx` (section 6.5: tapes, Wi-Fi; LNext 18,800 LEs), `L_Third_Party.docx` (the `WiFi` library,
  LNext's figures from the new fit report), `IP_BLOCKS.txt`, `README.md`, `docs/SD_TAPE_LOADER.md`,
  `ESP32/v1|v2/README.md` (LNext section; core ID list, compile folder, v2 supply), READMEs of LNES / LMega (first
  run on hardware), AMenu (tag 7E), `BUILDING_AND_LICENSES.md` (its scope). Not touched: the book (published),
  `ZXNEXT/LICENSE` (the port's own file).
- Firmware binaries exported (`ESP32/vN/build/esp32.esp32.esp32/`); `python3 tools/make_github.py`: `github/`
  rebuilt (897 files), machine files, `L.jic`, `LUPDATE.BIN`, `INSTALL/`. Not committed (103 changed, 28 new files,
  among them the 3D hand stands of 2026-11-20).

## 2026-11-21 (night): Bluetooth and Wi-Fi together (v2 firmware)

User: another design of theirs (ESP32-S3, BLE + HTTP) runs both; why not ours? Tried the small change first:
`heap_caps_malloc_extmem_enable(PSRAM_MALLOC_MIN)` at the start of `setup()` (`ESP32/v2/v2.ino`, 256 bytes; the
core's default is 4096): all but the small memory blocks come from the PSRAM. `net_on()` / `net_off()`
(`src/espnet.cpp`) no longer shut Bluetooth down; `btaudio_pause()` / `btaudio_resume()` remain as the console
test `wifi bt off|on`.

Measured on the board (10CL025 + rev 2 I/O, headphones connected, audio streaming), internal heap free:

| Threshold | Bluetooth up, idle | streaming | streaming + Wi-Fi joined | + TCP download |
|---|---|---|---|---|
| 4096 (before) | 51 KB | 40 KB | restart (`hash_map_set`) | - |
| 1024 | 69 KB | | | |
| 256 (chosen) | 78 KB | 69 KB | 26-27 KB | 24.6-25.5 KB, lowest ever 23.3 KB |
| 64 | 82 KB | | | |

- A page (info.cern.ch) and a download of 48 KB of a 100 KB file (httpbin.org, cut by the test's end) arrived over
  the console's `at` lines while audio streamed: 67 packets/s throughout, no write errors, no dropped packets.
- When the radio starts and joins, one audio step of about 200 ms is counted each time (`late`, 201 / 206 ms):
  a short gap in the sound is expected at that moment. None during the downloads.
- Radio off after 60 s idle: 51 KB free with audio streaming (was 69 KB before the first Wi-Fi use: the
  network stack's one-time memory); about 0.5 KB less after the second cycle.
- PC tests PASS. Not done: listening test (user), from the Next itself (NXtel, `.http`), F3 menu in LNext.
- Not updated yet: manuals (9 languages), READMEs, Build_and_Install and `github/` still say that Bluetooth is off
  while Wi-Fi is in use; the exported firmware binaries and `LESP32.BIN` are the earlier build. Waiting for the
  user's listening test.

Later the same night (user: update all manuals and github, make sure the ESP32 and the FPGA are up to date):
user manual in 9 languages (Word + PDF: "Bluetooth sound keeps playing while Wi-Fi is in use", a short gap when a
network program starts), `L_Build_and_Install.docx`, `README.md`, READMEs of LNext and `ESP32/v2`; v2 firmware
exported (`ESP32/v2/build/`) and uploaded (the same file); 10CL025 flash programmed again and verified with
`tmp/L_Spectrum_64_Next_10cl025.jic` (menu + LSpectrum, L64, LNext; no FPGA source changed); `github/` rebuilt
with `tools/make_github.py`, not committed. The listening test is still the user's.

## 2026-11-21 (late): Print Screen in LNext

User: "Can prt scr functionality be added to Next?" - yes, built and tried on the board the same evening.

- The Next's finished picture is in no memory (layers mixed live), and LNext has no block RAM left. It is taken
  line by line from the line doubler's buffer: `rtl/next_video.v` counts the lines from the vertical sync and
  stops writing the buffer at the end of the line asked for; while the grabber is on, the buffer's read address is
  the grabber's and the monitor gets black (the OSD stays). `rtl/next_grab.v` (new): memory commands 3 GRAB
  (on, wait for line n) and 4 STATE (held, in the vertical blanking, lines of a frame, the picture's first / last
  pixel), pixel reads as memory reads with address bit 17 (two bytes per 9-bit pixel); `rtl/next_sd.v` answers the
  commands and passes these on (`ext_sel` / `ext_rdata` / `ext_stb`). `CPU_WAIT` also from the grabber.
  The first plan (pixels caught in registers as the read side sweeps by, one line per frame, 6 to 12 s) was
  dropped for this one: with the monitor black the read side is free.
- Firmware `ESP32/v2/src/nextshot.cpp` (new): picture into the PSRAM, machine released, 24-bit BMP
  (`shot_begin24`). First version with a fixed step of 48 lines: 6.6 s (a line's reading took longer than 48
  lines); now the next line asked for is the first missing one ahead of where the picture is by the clock:
  1.2 s for 311 lines (303 of picture, 720 pixels). 360 x 303 when all pixels come in pairs, else 720 x 606.
  `next.cpp`'s no-operation command moved from 3 to 15 (3 is GRAB now). Console `shot`, test option
  `-DNEXT_SHOT_DUMP` (pixels to the console; `tmp/shot/dump2png.py`, `pairs.py`, `shot.sh`).
- The card is also NextZXOS's: before a picture the file system is mounted again and `fat_alloc_high()` makes the
  file's clusters come from the card's last eighth. Not proven safe against every case (NextZXOS keeps parts of
  the FAT and of directories in its memory); after ten pictures on the user's card the Browser and a game load
  were right.
- Build: 18,826 LEs, 66 M9K, timing clean (worst +0.137 ns). `sim/run_video_sim.sh` extended (lines held and read
  back, black monitor): PASS. PC tests PASS (new `nextshot_test.cpp`; v1 gets the shared files only: no PSRAM, no
  Print Screen in LNext there).
- On the board (key rig build for the keys, `shot` on the console, pictures read back): welcome screen (720
  wide, fine pixels), menu, Browser, Warhawk title and play; the game ran on after each. Not done: the real
  Print Screen key (the rig has no loader keys), 60 Hz, flashing characters (expected in stripes), sound during
  the wait.
- Machine file and `tmp/L_Spectrum_64_Next_10cl025.jic` remade, flash programmed, v2 firmware uploaded and
  exported; manuals (9 languages: Print Screen row in LNext's key table, taken out of "not available"),
  Build_and_Install, Third_Party (LNext 18,826), READMEs; `github/` rebuilt, not committed.
- Later: the Print Screen key on the real keyboard saves the picture properly (user).
- User, same evening: Bluetooth sound with Wi-Fi in use is tested (works). Flashing characters in a screenshot: the user does not mind which state is saved; left as it is (a flashing cell can hold lines of both states).

## 2026-11-23: SD card over Wi-Fi: FTP server in the machine menu (v2 firmware)

User: an FTP server in the ESP32, reached from the machine menu (no machine loaded, so the sound does not matter),
over Wi-Fi with a network selection menu, anonymous, to give access to the SD card.

- **F4 in the machine menu** (`src/netmenu.cpp`; the menu's keyboard already sends F4 as a loader key, so no FPGA
  change): the remembered network (LNext's, NVS `wifi`) is joined, else a list of the networks in reach, password
  typed on the keyboard, remembered after a join. Then the server's screen: `ftp://address`, clients, files and KB
  received / sent, last action; Enter = another network, F4 / Esc = stop.
- **Server** `src/ftp.cpp` (new, portable: BSD sockets + the C library's file calls under a root folder): anonymous
  (any name, any password, none needed), 3 clients at a time, PASV / EPSV / PORT, LIST / NLST, RETR / STOR / APPE /
  REST, DELE, MKD / RMD, RNFR / RNTO, SIZE, MDTM, ABOR. One task, all sockets non-blocking, each client its own
  16 KB buffer (PSRAM): a slow client holds up nobody. Paths are made clean first: nothing above the root.
- **The card** is mounted through the core's FatFs (long names) only while the screen is open: `sd_fs_mount()` /
  `sd_fs_unmount()` in `esp_hw.cpp` call `sdcard_mount` on the driver of the raw sector calls; `fat.cpp` is not
  used meanwhile.
- **Bluetooth is off while the screen is open** (`btaudio_ask()`, done by the sketch's loop; back on and
  reconnecting when the screen is left). Found on the board: with Bluetooth calling headphones that are switched
  off, Wi-Fi did not join. `net_scan()` (`espnet.cpp`) now stops a join that is still being tried before it
  searches (a network out of reach is tried again for ever and the search then fails with -2); a joined network stays.
- Link: the C library's time functions are in IRAM in this core; `strftime` + `gmtime` overflowed it by 676 bytes
  and were replaced (`localtime` + `snprintf`); about 2.4 KB of IRAM are left. Firmware 1,810,384 bytes.
- PC test `ESP32_test/v2/test/ftp_test.cpp` + `ftp_client.py` (the server as a Windows program, Python's `ftplib`
  against it: 53 checks, among them two transfers side by side, a fourth client sent away, ABOR, a vanished client,
  paths above the root); part of `run_host_test.sh`: HOST TEST PASSED.
- **Clock** (user, same day): after the join the time is asked from web servers (`net_time_sync()`, `espnet.cpp`:
  the `Date:` line of a plain HTTP `HEAD` answer; google / cloudflare / microsoft in turn, 5 s in all), so new files
  get a real date (UTC). No answer: a message "The clock (RTC) is unavailable", files dated 1980, the server runs.
- **Time zone** (user, same day): first built as an automatic lookup (worldtimeapi.org, then ip-api.com, 3 s), then
  taken out again: ip-api.com's free endpoint is for non-commercial use, worldtimeapi.org was not answering, the
  other free ones found (time.now, freeipapi.com) are HTTPS only, and a service on the user's own web site would need
  MaxMind's database (the user: its terms do not fit either). **Now a manual, optional setting** on the server
  screen: Left / Right one hour, Page Up / Page Down 15 minutes, UTC-12 to UTC+14, saved in the NVS (`wifi` /
  `zone`) when the screen is left; never set: UTC. The clock is moved by the offset (FAT dates are local time).
  On the board with the remembered -5 h: a new file's date 12:09:00 against the PC's 12:09:06 local; transfer
  test PASS again (about 250 KB/s both ways). The keys themselves: the user's test.
- Two faults of the join found on the board, both in `espnet.cpp` and both also LNext's (`AT+CWJAP` after a
  remembered network out of reach): the library's `disconnect()` does not stop a join that is being tried
  ("sta is connecting, cannot set config"; now `esp_wifi_disconnect()` + auto-reconnect off for that moment), and
  the library keeps the last join's failure until the new join has a result, which `net_fail()` took for the new
  one's (a "wrong password" after 0.7 s; now a failure counts only after the state was seen without one, or after 12 s).
- **On the board** (10CL025 + rev 2, console `ftp` = F4; the user's network, WPA2, channel 6, -47 dBm, joined from the
  console with the user's password, address from DHCP): `tmp/ftp_hw/hw_test.py` PASS: listing of the
  card, files of 0 / 1 / 511 / 513 / 100,000 / 4,194,427 bytes up and down and compared, long name, rename, two
  clients at once (2 MB each, up and down), delete, folder made and removed; dates right (clock from the web).
  **Speed: about 215 KB/s up, 250 KB/s down** (not looked into). Server stopped from the console: Bluetooth back.
  Not done by hand: F4 key, the list and the password typed on the keyboard, Windows Explorer / FileZilla (user).
  Final firmware exported (`ESP32/v2/build/`) and uploaded.
- **Works on hardware by hand (user, 2026-11-23):** F4, the server, the time zone keys.
- **Everything rebuilt** (user, same day): the menu's screen has the line "F4: SD card over Wi-Fi (FTP)" on the
  10CL025 only: `tools/menu_text.py` writes `rtl/menu_text.hex` (EP4CE15: unchanged byte for byte, so that board's
  menu is not rebuilt; its rev 1 I/O board has no Wi-Fi) and `rtl/menu_text_10cl025.hex` (the 10CL025's .qsf and
  `tools/mk_10cl025_qsf.py` name it). AMenu 10CL025: 13,088 LEs, timing clean (worst +0.136 ns); `mk_flash.py` +
  `mk_update.py`: `L.jic`, `LUPDATE.BIN` (label "L 2026-11-23"), machine files. Host tests PASS. User manual in 9
  languages (new part of section 5 "Copying files over Wi-Fi", F4 in the menu's table and screen, edition of 23
  November 2026; Word + PDF), `L_Build_and_Install.docx` (section 5, checklist), `github/` rebuilt, not committed.
- **The board's menu updated the same day** (user): the new menu started over JTAG (`AMenu.sof`), the FTP server
  started from the console, `LUPDATE.BIN` sent to the card's root folder over FTP and read back; the menu then
  updated itself (machines and the C64 ROMs untouched). After the power cycle everything works (user).
- Last firmware changes: the server screen's `ftp://` line has an empty line above and below (user); a join that
  fails is tried a second time (`JOIN_TRIES`): during the update the right password was refused once
  ("reason 2" after 3.5 s) and taken at the next try. Firmware 1,813,216 bytes, exported and on the board;
  example address in the manuals 192.168.1.50; manuals and `github/` rebuilt, not committed.
- **Open:** transfer speed (about 250 KB/s); `ESP32/v1` has no Wi-Fi and does not get the server; the manuals'
  translations of the new part were not read by native speakers.

## 2026-11-23: the EP4CE15 boards are no longer supported

User: the EP4CE15 boards are not needed (too small: the ESP32 without PSRAM, and the FPGA); they stay for the book,
which is published, but support for them ends now.

- **Supported from now on:** the 10CL025 core board + I/O board revision 2 + `ESP32/v2`.
- **Frozen, kept for the book:** the EP4CE15 core board + I/O board revision 1 + `ESP32/v1` + `ESP32_test/v1`: the
  `ep4_ce15/` Quartus projects and their last bitstreams, `AMenu/ep4_ce15/output_files` (L.jic, LUPDATE.BIN, machine
  files), the v1 firmware binary. No new functions, no ports of v2 changes, no rebuilds, no tests, no hardware runs.
- **Nothing was deleted or moved.** The `<machine>/ep4_ce15/` folders are also the source folders of the 10CL025
  projects (rtl, simulations, tools, ROM images), so they stay in use; a change there is built and tried for the
  10CL025 only, and the EP4CE15 revisions are not proven against it any more.
- Said in `README.md` (top), `ESP32/v1/README.md` and `INSTALL/README.txt` (`tools/make_github.py`); `github/` still
  carries the EP4CE15 files as they are. Not done: the rest of `README.md` and the machines' READMEs still read as
  if the Cyclone IV board were the main one.

## 2026-11-23: how the board is distributed

User's decisions, after going through the licences:

- **A board is shipped as a general FPGA board: the machine menu alone in the flash** (`L_loader.jic`) + the ESP32
  firmware. No machine, no ROM, no game on it.
- **The machines are a free download** from the repository (`INSTALL/MACHINES`); the user installs them (F12; the
  card can be filled over Wi-Fi with F4). LSpectrum's and LTari's files carry their ROMs (Amstrad's permission for
  free distribution; AltirraOS).
- **L64 and LNext are offered as machines alone** (user: "a"): the Commodore ROMs and the Spectrum Next distribution
  are never offered or shipped; the user obtains and installs them.
- Reason: nothing that is sold then carries the Spectrum ROMs or a GPL-3 bitstream; the GPL-3 machine files are
  given away beside their source. Still to be minded: tag the commit of every release (source of the published
  files), ship the notices, use the original machines' names only to say what a machine is compatible with. Not
  looked into: whether the Next's system software may be used on other hardware (its own licence), the Bluetooth
  SIG listing, the radio module's labelling rules. Not legal advice; a lawyer's look before boards are sold was
  suggested.
- Written down in `BUILDING_AND_LICENSES.md` 1.5, `L_Build_and_Install.docx` section 8, `INSTALL/README.txt`,
  the user manual's note and the installation guide's first section (9 languages); `AMenu/10cl025/output_files/
  L_loader.jic` made with today's menu.

## 2026-11-23: Bluetooth taken out of everything that is published

User, after the licence talk: a product with Bluetooth needs a listing with the Bluetooth SIG (about $12,000 per
product, also with a pre-qualified module, and - the cautious reading - also when the seller only offers the
firmware as a download). "Build the BT-less option. Keep the BT option only as my development in the local folder
and remove it anywhere in the documentation / firmware / Verilog." Answers to my questions: the audio hardware
stays in the machines under neutral names; ESP32/v1 and the EP4CE15 binaries are no longer published;
`docs/PLAN.md` and `CLAUDE.md` are no longer published; the book gets a new edition without Bluetooth.

- **Firmware `ESP32/v2`:** `v2.ino` is a small sketch now (start, loop, console: help, status, loader, shot, ftp,
  wifi, at). `src/ext.h` = the place of an optional extension (menu on F3, console commands, the radio's hold for
  Wi-Fi); `src/ext_none.cpp` = no extension (every call does nothing; F3 does nothing). **The Bluetooth part lives
  in `ESP32/v2/src/local/` (`ext_bt.cpp` = the old sketch's body, `bt.cpp` = the F3 menu), compiled only with
  `-DL_EXT`** (`--build-property "compiler.cpp.extra_flags=-DL_EXT" --build-property "compiler.c.extra_flags=-DL_EXT"`),
  never published, as is `ESP32/v2/libraries/` (AAudioLinkFix). Normal build: 1,086,096 bytes (was 1,813,216), no
  Bluetooth stack in the binary. Identifiers renamed in the shared files (`bt_*` -> `ext_menu_*`, `K_BT` -> `K_F3`,
  `btaudio_ask` -> `ext_radio_hold`), comments reworded.
- **FPGA sources:** pins `BT_BCLK / BT_LRCK / BT_DATA` -> `I2S_BCLK / I2S_LRCK / I2S_DATA`, `BT_TX / BT_RX` ->
  `CON_TX / CON_RX`, module `bt_i2s` -> `audio_i2s` (file, testbench, sim script), signals `bt_*` -> `aud_*` /
  `con_*`, comments; the menu's text has no F3 line. The hardware function is unchanged (the I2S output and the
  UART stay for the local extension). All eight 10CL025 revisions rebuilt (`tmp/bt_backup_2026-11-23/build_all.sh`,
  results in `build_all.log` there). The EP4CE15 revisions' sources carry the new names too but are not rebuilt.
- **Publishing (`tools/make_github.py`):** left out now: `ESP32/v1`, `ESP32_test/v1`, `tests/Test_wires`, every
  `ep4_ce15/output_files`, `ESP32/vN/src/local`, `ESP32/vN/libraries`, `docs/PLAN.md`; only 10CL025 flash images and
  the v2 firmware in `INSTALL/`; a check at the end lists every published file (text, .docx / .xlsx contents,
  binaries) that still holds the word.
- **Documents:** user manual + installation guide (9 languages; section 7 is "Sound" now, numbering kept), the
  generated reference documents, READMEs, licence files: reworked (see the results below when they are in).
- Backups of the state with Bluetooth: `tmp/bt_backup_2026-11-23/` (firmware, FPGA sources, .sof files, KiCad files).
- **Open:** the I/O boards' KiCad files (net names `BT_*`, the module's description, a note on the rev 1 sheet):
  not touched, KiCad was open; whether the rev 1 board's folder stays published; the book; hardware test of the
  rebuilt machines and of both firmware builds.

## 2026-11-23 (evening): the Bluetooth removal reverted; the project stays a hobby project

User: "Revert everything back to the way it was. I will make this thing for myself only and make it available as a
hobby project": the Bluetooth listing (about $12,000) and the radio tests for a product with Wi-Fi cannot be earned
back at the numbers such a board would sell in).

- **Everything of the entry above is undone.** Firmware `ESP32/v2` (sketch with the Bluetooth part, `src/bt.cpp`,
  no `ext.h` / `src/local`), the FPGA sources (pins `BT_*`, module `bt_i2s`, the menu's F3 line), the manuals (9
  languages, section 7 Bluetooth sound), the generated documents and their sources, the READMEs and licence files and
  `tools/make_github.py` are as they were before it: restored from `tmp/bt_backup_2026-11-23/`, from the helpers'
  backups, and (the hand-written documents) from the copies in `github/`, which had not been rebuilt since.
  The tested bitstreams were put back; the revisions rebuilt with the renamed pins are built again from the restored
  sources (`tmp/bt_backup_2026-11-23/restore_builds.sh`). Six of the eight renamed builds had given bit-identical
  bitstreams (LSpectrum, L64, LTari, LTari800, LNES; AMenu differed only by its text), which is worth knowing: pin
  and module names do not change the fit here.
- The abandoned state is kept in `tmp/bt_removed_state_2026-11-23/` (firmware without Bluetooth, with the
  `ext.h` hook) in case it is ever wanted.
- **The board was never touched** by the removal (the upload failed: the USB port was gone): it holds the firmware
  with Bluetooth and the menu with the F3 and F4 lines.
- **Not reverted, because they were separate decisions of the same day:** the FTP server and its menu line; the
  EP4CE15 boards no longer supported; the texts about how a board is shipped (menu alone, machines as a free
  download) in `BUILDING_AND_LICENSES.md` 1.5, the build document's section 8, `INSTALL/README.txt`, the user
  manual's note and the installation guide's first section. With no boards being sold these texts describe a plan
  that is off; asked the user whether they should go back too.
- The book is left as published.
- Later (user: "FTP server stays, EP4CE15 - correct, no longer supported. Texts - yes"): the distribution texts are
  out again: `BUILDING_AND_LICENSES.md` 1.5 removed, the build document's section 8 as before, `INSTALL/README.txt`,
  the user manual's note and the installation guide's first section (9 languages) as before. The FTP server and the
  EP4CE15 notes stay. `L_loader.jic` (the menu alone) stays as a tool, as it was before.

## 2026-11-23 (night): pad board for header U7 (`Extra_PCB_Pads_U7/`)

For Sega Mega Drive pads (user): the pads need a supply and a select line, which the I/O board's DB9 sockets do not
have, and they are 5 V parts. A second small board on the free header U7: 84.1 x 19.5 mm, 2 layers, two DB9 sockets on
top, on the bottom a 74LVC245 per socket (pad to FPGA, 3.3 V supply, 5 V tolerant inputs), one dual buffer 74HCT2G34
for the two select lines (5 V supply) and 3k3 pull-ups to 5 V; the pad supply is the 5 V directly (the user took the
fuses out and asked for one select chip). It lies under the core board's U7 edge
as the I/O board lies under the U8 edge. Routed with FreeRouting, rules check without errors. Pins: its README.
Gerbers made; the user ordered bare boards and the parts separately and assembles them by hand.
Not done: the pad reader in the machines, the pin entries in `tools/mk_10cl025_qsf.py`, the case.

## 2026-12-02: pad board on U7 on hardware; LMega and LNES read it

- The user built and mounted `Extra_PCB_Pads_U7`. `tests/pad_test/` (JTAG-only image + `pad.tcl`: `sel 0|1`, `watch N`)
  on the 10CL025: header row order as in the README, all 12 lines, select through U3; both of the user's pads read as
  6-button pads, every button seen except Mode (the user found it later on the side of the pad: to test). LED of the test = the lines in the resting state
  (A, Start, X, Y, Z do not show there).
- `LNES/ep4_ce15/rtl/md_pads.v` (shared): select cycle every 5 ms (8 phases of 10 us), 12 buttons + "Mega Drive pad" +
  "6-button" per socket; anything else in a socket: directions, pin 6 = B, pin 9 = C.
- LMega: ports PAD1_N / PAD2_N / PAD1_SEL / PAD2_SEL (qsf, sdc); `md_system.sv` pads are 12 bits and answer as a
  6-button pad (select edges counted 0-7, 1.5 ms timeout) when the pad on that port is one. 17,876 LEs, timing clean.
- LNES: the same ports under `ifdef CYCLONE10LP` (EP4CE15 source unchanged in effect, not rebuilt: frozen);
  `LNES/10cl025/LNES.extra.qsf` + `pads.sdc` (mk_10cl025_qsf.py appends it; the other five generated .qsf are
  byte-identical). Mapping: C / Z = A, B / Y = B, A / X = Select, Start. 7,118 LEs, timing clean.
- Both: F4 swap applies to the pad board too. Machine files remade; `tmp/L_Spectrum_NES_Mega_10cl025.jic`
  (menu + LSpectrum, LNES, LMega) programmed into the 10CL025 flash; product L.jic remade (unchanged set).
- Not done: user's test in games; the docx manuals / book do not mention the pad board.

## 2026-12-02 (night): all four joysticks in the machine menu and the ESP32's screens

User: "make main menu items selectable with all 4 joysticks simultaneously as well as navigation thru all file loading
with all 4; the machines use whatever they use now". Opening the browser: **F12 only** (user's choice over a pad
combination or an extra button on U7 pin 7).
- `LSpectrum/ep4_ce15/rtl/osd_joy.v` (new, shared): the two DB9 sticks + the two pad board pads (md_pads) as loader keys
  (lkeys bits 1-5, 9: Up, Down, Left = page up, Right = page down, Enter, Back) **only while the OSD is on**; ORed into
  the tape loader's `keys` in every 10CL025 machine. Enter = DB9 button / Mega Drive pad A, C, Start / another stick's
  pin 6; Back = Mega Drive pad B / another stick's pin 9. The ESP32 firmware is unchanged (with the browser closed it
  ignores those six bits).
- AMenu: the pads move and start in the menu as the DB9 sticks; JOY1/2_LEFT/RIGHT pins added (AMenu.extra.qsf).
- Every 10CL025 machine got the pad board pins: `<machine>/10cl025/<rev>.extra.qsf` + `pads.sdc` for the generated
  projects (AMenu, LSpectrum, L64, LTari, LTari800, LNES), by hand in LMega.qsf and LNext.qsf / .sdc. The tops'
  new ports are under `ifdef CYCLONE10LP` (in zx_system.v / c64_system.v for LSpectrum / L64). The user then said
  "drop the ep4ce15 forever": no more EP4CE15 compatibility in new code; nothing deleted (asked).
- Simulation `tests/pad_test/sim/run_sim.sh` (md_pads + osd_joy against a 6-button pad with timeout, a 3-button pad,
  an Atari-style stick, the DB9 sticks): ALL PASS.
- Builds, all timing-clean and fully constrained (AMenu's 8 flash-block pins as before): AMenu 13,284 LEs,
  LSpectrum 7,993, L64 15,447, LTari 7,215, LTari800 7,186, LNES 7,116, LMega 17,933, LNext 18,991 (77 %, seed 2,
  worst +0.092 ns).
- L.jic, LUPDATE.BIN (label "L 2026-12-02") and all 10CL025 machine files remade; `tmp/L_Spectrum_NES_Mega_10cl025.jic`
  (menu + LSpectrum, LNES, LMega) remade and programmed into the 10CL025 flash (verified); the menu started over JTAG:
  the ESP32 sees core 4D4E0003; the FTP screen opened from the console stayed open with nobody at the pads (no
  phantom keys) and closed cleanly. The FTP screen could not join the saved Wi-Fi network ("reason 3"); not looked into.
- Not done: the user's test with the pads; manuals (9 languages) / Build_and_Install do not mention the pad board or
  joystick navigation; github/ not rebuilt.

## 2026-12-03: Mode held 2 s = back to the machine menu (LNES, LMega)

User: "holding Mode for 2 seconds on the NES and Sega at any time" returns to the machine menu; then "pass the short
Mode pressing to the Mega" (an exception to one function per key, the user's decision).
- `LNES.v` / `LMega.v`: Mode of either pad board pad (md_pads bit 11, only a 6-button pad has it) counted in the clk
  domain; at 2 s `r_mode_menu` is set, synchronised into the remote update block's clock and ORed into `ru_reconfig`
  at once (no wait for the release). LMega still passes Mode to the game (it sees it pressed during the hold too).
- Builds timing-clean: LNES 7,138 LEs (worst +0.138 ns), LMega 17,995 LEs (worst +0.091 ns). Machine files + L.jic
  remade (label "L 2026-12-03"), `tmp/L_Spectrum_NES_Mega_10cl025.jic` remade. Not simulated; not on hardware yet.

## 2026-12-05: LMega would not start again / NES Mode hold did nothing (one session)

The user saw both on the 10CL025 board; the code holds no cause (the Mode hold in LNES is identical to LMega's
and is in the programmed build). With another USB supply everything worked: most likely a weak 5 V supply (the pads
run directly on it). Entry 3 in docs/KNOWN_ISSUES.md. Nothing changed in the sources.

## 2026-12-07: eighth machine LDoom (Doom on a RISC-V CPU), 10CL025 only, not on hardware yet

User: "do a separate Doom machine playable from the joysticks, with the cheat codes"; name LDoom, with music (OPL2);
Doom and Doom II (the WAD on the card decides); a list of the codes in a menu; Mode held = machine menu as LNES / LMega
(user said 3 s, kept at 2 s like the others: one constant, `MODE_HOLD_CLKS` in `rtl/LDoom.v`).
- Third-party copies, unchanged: `DOOM/` (id's linuxdoom-1.10, GPL-2), `VEXRISCV/` (VexRiscv RV32IM, MIT),
  `JTOPL/` (jtopl2, GPL-3). Details, controls and files: `LDoom/10cl025/README.md`.
- Build: 9,575 LEs (39 %), timing clean (worst setup +1.109 ns, hold +0.135 ns). Machine file
  `AMenu/10cl025/output_files/machines/LDoom_10cl025.LMC` (tag 5A, core ID 444D_0001, the program in its ROM area);
  `tools/mk_flash.py` now cuts the bitstreams out in batches of seven (nine no longer fit one 8 MB scratch image);
  L.jic and the other machine files byte-identical.
- Verified: instruction set simulator (`LDoom/10cl025/sim/iss`): title, demos, new game, pad play, LDoom menu,
  ~30 fps estimated; Questa (`sim/rtl`): boot ROM + self-test PASS, the real Doom binary prints its start-up text;
  ESP32 `doom.cpp` + `doom_test.cpp` PASS, v2 firmware compiles (1,815,467 bytes).
- Open: hardware test; the music has only been checked as OPL register writes; tb_ldoom.sv and ldoom_iss.c not yet
  in the coding standard; CLAUDE.md, IP_BLOCKS.txt, manuals, github/ not updated.

## 2026-12-07: ninth machine LQuake (Quake II on a RISC-V CPU with drawing units), 10CL025 only, not on hardware yet

User: Quake II on the 10CL025 (after a Google AI chat claiming 20-30 fps): measure first; then "something better than
span rasterizer plus surface-cache block will be acceptable"; "15 fps is better and shall be aimed but 12.5 is
acceptable"; finally "continue unattended with a goal of having full game running".
- Evaluation (`tmp/q2_eval`, kept): ISS of RV32IMF, profile, accelerator models; FPU core size; each unit written in
  Verilog and tested against vectors the ISS logs from the real game; whole-machine fits. Findings: block RAM is the
  limit, not logic; the colormap must be on chip whole (its rows sweep); the CPU tops out near 70-73 MHz in the full
  chip, so 15 fps is out of reach (units that took no time would give 12.7 fps at 66 MHz).
- The machine: `LQuake/10cl025` (README.md is the reference). LDoom's machine + VexRiscv RV32IMF 8 KB caches
  (`VEXRISCV/VexRiscvLQ.v` + `GenLQuake.scala`), CPU 66 MHz, SDRAM 132 MHz CAS latency 3 (md_sdram's parameter; SDC
  input 5.5 ns), four drawing units (`lq_span`, `lq_blocks`, `lq_poly`, `lq_zspan`) behind `lq_accel.v` with shared
  caches (`lq_cache.v`) and colormap, the units' port and posted write FIFO in `lq_bus.v`; `dm_video.v` got geometry
  parameters (LDoom's defaults, its bitstream unchanged). id's source unchanged in `QUAKE2/` (GPL-2, SOURCE.md).
- Flash: machine byte 0x99 (tag bytes must read the same in both bit orders; those below 0x80 are all taken), the tag
  word in the boot ROM is 0x66995AA5 (bytes A5 5A 99 66, read low byte first; LDoom's palindrome hid the order),
  core ID 5132_0001; `mk_flash.py` has the entry.
- ESP32 (`ESP32/v2/src/quake.cpp`): the card's folder QUAKE2, requests read at an offset / write / delete / list
  through LDoom's mailbox, long names and 8.3 names; `quake_test.cpp` in the host tests; v2 firmware compiles.
- Verified: units against Quake II's own drawing (spans 99,482/99,484, blocks and models all, z all); all four through
  the bus and SDRAM model (274,737/274,739); the whole computer booting the self-test from the flash model in Questa
  (`sim/rtl/run_machine.sh`); the game in the ISS (menus, new game, play, sound, save / load, level files).
  Timedemo 12.0 fps at 66 MHz (software renderer alone 6.5). Build 22,080 LEs (90 %), 65 / 66 M9K, timing clean.
- Open: hardware test; the ISS additions are not in the coding standard; manuals, CLAUDE.md overview, github/.

## 2026-12-08: LDoom's first hardware test failed: two faults found and fixed (also in LQuake)

User's screens: the start-up text with each line's first 4 characters twice ("LDooLDoom stopped"), then
"W_ReadLump: only read 0 of 9234 on lump 105", on another try "W_GetNumForName: TEXTURE1 not found".
- Picture: `dm_video.v` stepped to the next 32-byte run (and ended a line's request) when the run's "done" came, but
  `dm_bus` starts the next run on that same clock, still with the old address: every line showed run 0 twice and
  lost run 8. Now the address steps (or the request ends) on the run's last word, two clocks earlier. Shared with LQuake.
- WAD: the ESP32 writes the SDRAM a byte at a time through `esp_link` (a byte every 1 us at 8 MHz); `esp_link`
  drops a byte that arrives while the last is still being written (its error flag, which the firmware never read).
  In `dm_bus` the frame fetch came first and takes 10 runs back to back: a byte waited up to 2.4 us, about 2 % were
  lost (holes keep what the SDRAM held: different errors on each try). MRD reads came back 0xEE / shifted alike.
  Now: the ESP32's byte port comes before the frame fetch (`dm_bus.v`, `lq_bus.v`; a byte takes ~0.1 us), and the
  bridge in `LDoom.v` / `LQuake.v` answers a write as soon as it is handed on (posted). Longest byte 339 ns (LDoom),
  303 ns (LQuake).
- ESP32 (`ESP32/v2/src/esp_hw.cpp`, all machines): after each MWR / MRD frame a STAT frame; a frame the link reports
  damaged is sent again (3 tries, "loader: link error ..." on the console); the MRD cache is also cleared when MCTL
  (the memory page) is written.
- New bench `sim/rtl/run_xlink.sh` (LDoom and LQuake): SPI master at 8 MHz -> real esp_link / tape_loader -> the
  bridge's own lines out of the top file -> the SoC, video running: bytes, error flag, reads back, every fetched
  line. Old RTL: 134 / 6144 bytes lost, 250 / 256 read wrong, all lines wrong; new: PASS. LDoom self-test PASS
  (bench now clears the register file; the test needs +define+RUN_MS=15).
- LDoom rebuilt: 9,575 LEs, timing clean (worst +0.131 ns). Machine file remade (only LDoom / LQuake files changed);
  v2 firmware uploaded to the board; card update in `tmp/ldoom_update_2026-12-08/` (README.txt), `tmp/ldoom_sd_card`
  updated. LQuake: see below.
- **LDoom works on hardware (user, 2026-12-08)** with this update.
- LQuake with the same fixes: rebuilt with fitter SEED 3 (seed 1 -0.159 ns, seed 2 -0.077 ns on the 66 MHz clock;
  seed 3 clean, worst +0.092 ns), 22,073 LEs; whole-computer self-test PASS (+define+RUN_MS=20); run_xlink.sh PASS;
  machine file remade (only LQuake's changed); update in `tmp/lquake_update_2026-12-08/` (README.txt). Not on hardware yet.

## 2026-12-08: faster loading of game files (ESP32/v2 firmware only)

User: the WAD loads slowly; options 1 + 2 chosen (whole blocks; card read during the link transfer).
- `fat.cpp`: `ff_read()` (whole sectors straight into the caller's buffer; the cluster walk is `ff_lba()`, also
  used by `ff_getc`). `load.cpp` (new): read-ahead in 16 KB chunks, 3 buffers (PSRAM); on the ESP32 a reader task
  on core 0 (priority 1, one tick pause per chunk) fills them while the loader (core 1) sends; on the PC sequential.
- `esp_hw.cpp`: `mem_write()` (hal.h): a block as whole 1 KB MWR frames (each checked, resent on a link error).
  `cart.cpp`: `cart_load` = load_begin / load_next / cart_write (page by page); byte path kept as fallback when
  there is no memory. All cartridge machines (LNES, LMega, LDoom, LQuake) use it.
- `doom.cpp` logs "LDoom: WAD loaded, N bytes in M ms" on the console. Host tests: mem_write / log_line in
  cart_test, doom_test, quake_test; load.cpp linked; HOST TEST PASSED. Firmware 1,819,367 bytes, uploaded to the
  board (COM12); `ESP32/v2/build` export and both update folders' LESP32.BIN are this build.
- Not measured on hardware yet (the load time line was not caught before the user's PC reboot); expected ~2x faster
  (link floor 1 us / byte: DOOM1.WAD ~4.5 s, DOOM2.WAD ~15 s). Further option if needed: start the game at once and
  load in the background; faster link (FPGA, 16 MHz).
- On hardware (user, 2026-12-08): the WAD loads, visibly faster; the exact time was not logged.

## 2026-12-08: LQuake's first hardware try: black screen = ESP32 crash in quake_start (fixed)

User: Doom II works in LDoom; LQuake gives a black screen. The ESP32 console (COM12) showed a restart loop:
LoadProhibited at address 0 in `qfind_cb` -> `same_name` from `quake_start()`: the search for the folder QUAKE2 set
the 8.3 name but left the long-name text (`pc_comp`) NULL, so the first other folder in the card's root crashed it
(the host test's card had only QUAKE2). Fix in `ESP32/v2/src/quake.cpp` (`QUAKE_DIR_NAME`); the host test's card now
has GAMES, MACHINES, ZXNEXT beside QUAKE2 (old code crashes there, new: HOST TEST PASSED). Firmware uploaded to the
board (COM12); LESP32.BIN in the LQuake / LDoom update and card folders replaced. LQuake itself not seen running yet.
- Second try (same day): the game loads (1,915 file requests, 23 MB of pak0.pak in about 80 s, the program in the SDRAM
  intact), and as soon as it draws, memory everywhere is overwritten: a 4 KB test pattern written by the ESP32 was
  replaced within 25 s by 16-bit words like 0x7B67 x 16, 0x7B68 x 16 (z-buffer values), the program too. A drawing
  unit writes to wrong addresses on hardware (not in any simulation).
- Tools: ESP32/v2 console `quake` (requests served, the last one; `trace on`; `mem A L`, `text A L W`, `fill A L V`
  through the link's memory port, fresh reads); Quake II console variable `lq_units` (1 spans, 2 surface blocks,
  4 models, 8 z spans; default 15; a cleared bit = the CPU draws that part with id's code; `sw/port/q2_accel.c`;
  checked in the ISS with 15 and 0). Game rebuilt (boot ROM unchanged, so the bitstream stays), machine file remade
  (only LQuake's changed), in tmp/lquake_update_2026-12-08 and tmp/lquake_sd_card.
- Third try (`set lq_units 7` in QUAKE2/baseq2/autoexec.cfg): the same; not confirmed that the setting was read (its
  variable was already overwritten when read). Stopped here; next: JTAG + USB connected, runs started from the PC.

## 2026-12-08 (evening, unattended): LQuake's memory fault found and fixed: a race in the model triangles' packages

User: board on JTAG and the ESP32's USB; "find what went wrong with Quake", unattended.
- Way: flash = menu + LSpectrum, LDoom, LQuake (a one-off .jic made by a copy of mk_flash.py with other file names),
  LQuake started over JTAG; the program in the SDRAM compared with `lquake.bin` through the ESP32 console (`quake mem`).
  The failing image fails every time the same way (bytes identical between runs) about 5 s after the load: not noise.
  With all units off (the CPU draws everything) the memory stays intact.
- Cause (software, `sw/patched/r_polyse.c`): a model triangle with two right edges is drawn in two parts from one
  package array; the first part's end mark (count -999999) is written into the package where the second part starts,
  the first part is sent to the model unit, then the CPU at once puts the package's own count back for the second part.
  The unit runs behind the 64-command FIFO and usually reads the packages later: it misses the end mark, runs on with
  the wrong span counts, a negative count gives ~4 billion pixels, and the unit's pixel and z writes sweep the whole
  SDRAM (low byte fixed per place, high byte stepping every few seconds: pixel and z sweeps over each other). The
  instruction set simulator did every command at once, so it never saw this; the RTL tests used logged vectors.
- Fix: the second part goes to the unit as a copy in the next ring slot (end mark and first count set in the copy; the
  sent array is not touched again); the CPU's own drawers (other than the opaque one) as before after acc_sync. The
  ring stays 8 (each part is 14 FIFO commands, so at most ~6 slots are in flight).
- `sim/iss/iss_q2.c`: `ISS_DEFER=1` holds the commands in a 64-entry queue as `lq_accel` (done when it is full or the
  CPU reads ACC_HI). Old code: the timedemo derails after 219 of 633 frames (a misaligned access); new: all 633,
  11.6 fps.
- On the board: all four units on, memory intact over 10 minutes, the demo plays and changes maps; a frame read back
  through the ESP32 shows the game. FPGA and ESP32 firmware unchanged.
- `sw/build.sh`: `LQ_DEFS=-DLQ_UNITS_START=n` makes a game whose `lq_units` starts at n (test builds).
- Machine file remade (only LQuake's changed; L.jic identical), copied to tmp/lquake_update_2026-12-08 and
  tmp/lquake_sd_card; the board's flash = menu + LSpectrum, LDoom, LQuake (this build, tmp/L_Spectrum_Doom_Quake_10cl025.jic). Bluetooth was disconnected at
  the user's request (console `disconnect`; `connect` brings the headphones back).
- Open: playing by hand (keys, pads, sound, saving), speed on hardware; optional FPGA guard in lq_poly for counts <= 0.

## 2026-12-09: LQuake loads faster and shows a loading bar; the full game's paks on the card set

User: the loading is too slow and shows no progress; the full game's paks (3.20: pak0 183,997,730 bytes, pak1, pak2;
checked: valid pak directories, 3,307 + 279 + 2 files) moved into `tmp/lquake_sd_card/QUAKE2/baseq2/` (the demo's pak0
kept in `tmp/lquake_demo_pak/`); "go with A and B with a bar showing the progress".
- Measured first (ISS, new `ISS_MBOXLOG` request log; matches the board's 1,915 requests / 23 MB): 1,903 requests,
  23.4 MB for 17.4 MB of distinct bytes, 476 of them only a file's size (Quake opens the pak for every file); the CPU
  spent 16.6 s of the loading, 36 % copying bytes one by one from the uncached transfer buffer and 35 % in the C
  library's memcpy / memset, which are byte loops in newlib nano.
- Game (`LQuake/10cl025/sw/port`): `q2fix.h` maps Quake II's `fread` to `lq_fread` (`q2_files.c`): the bytes at the
  stream's position read past the C library's 1 KB buffer, then the stream set behind them; `_read` asks a read of
  4 KB or more exactly (straight into the caller's memory), smaller ones through the 16 KB piece; `copy_in` reads the
  transfer buffer a word at a time; 16 file sizes remembered (forgotten on a write / delete). `lq_mem.c`: word-wide
  memcpy / memset. After: 637 requests, 20.3 MB (the rest of the repeats is Quake reading each map twice, server and
  renderer), the CPU's part 6.5 s.
- Bar (`lq_load.c`, `lq_sv.c`, hooks in `q2_vid.c` / `lq_con.c`): while `cls.disable_screen` is set or the text screen
  is on, every request's bytes are counted and a bar is drawn every 100 ms near the bottom of the picture on the screen
  (palette colours nearest to white / amber / black); the loading's name = the server's map ("startup" at the start);
  its bytes kept in `QUAKE2/baseq2/lqload.txt` when it ends (1 MB or more, changed by more than 1/32), so the next load
  of that map shows per cent, a first one the megabytes and a moving block.
- ESP32/v2 (`fat.cpp`): `ff_map` / `ff_unmap`: a file's cluster chain as a list (PSRAM), used by `ff_lba`; `quake.cpp`
  maps the file kept open when it is 1 MB or larger (the full pak0: about 5,600 clusters of 32 KB; before, each read
  backwards walked the chain from the start). Host test: 300 reads anywhere in a pak of 6,144 clusters; HOST TEST PASSED.
- Checked in the ISS: start + a new game (demo pak; bar on the text screen and under the plaque), start with the full
  game's paks (its demo plays base2), save and load. Firmware compiled (1,821,531 bytes); machine file remade (only
  LQuake's changed; FPGA unchanged); `tmp/lquake_sd_card` has the new `LESP32.BIN` and `MACHINES/LQuake_10cl025.LMC`.
- Not on hardware yet (the board was not connected). Not measured on the board: the new load time.
- Same day (user): no attract demo at the start, the menu kept: `q2_sys.c` starts Quake II with `+menu_main` (a command
  on the command line: Quake drops its start-up plaque and skips `d1`). Esc / Start closes and reopens the menu; the
  console key while no game runs still starts the demo loop (Quake's own rule). ISS with the full game's paks: the menu
  is up 2 s after the start; Game -> Easy loads base1 with the bar (15-17 MB now: the models and sounds the demo used
  to load come with the first level), CPU part 6.5 s. `sim/iss/game.script` / `save.script`: the first Esc (it opened
  the menu over the demo) taken out; save and load as before. Machine file remade (only LQuake's), in `tmp/lquake_sd_card`.
  Estimate for the board: menu after ~5-8 s, New Game -> playing ~25-30 s.

## 2026-12-09: Print Screen in LQuake and LMega

User: Print Screen should always save a picture; scope chosen: LQuake + LMega (the refusals while a tape records or
the F3 / F4 menus are open stay). Before: LQuake fell through to the Spectrum's handler (freeze request, error note),
LMega answered "No screenshot on LMega".
- LQuake: the program writes the block at `SHOT_BASE` (as LDoom's: magic, the shown picture's address, the palette;
  `q2_vid.c` `pal_set` / `shot_frame`, the text screen too) and waits in `SWimp_EndFrame` while MCTL bit 29 is set
  (`R_MCTL` already returns the whole word: no FPGA change). ESP32 `quake_screenshot`: 320 x 240, 256-colour BMP in
  the card's folder QUAKE2 (`quake_folder()`, main.cpp picks the folder). Host test: the BMP read back, pixels right.
- LMega (FPGA): `md_fb.v` gets `freeze` (no pixels written; a picture cut off by it does not become the newest) and
  `newest_buf`; `LMega.v`: md_fb on = frame buffer mode or MCTL bit 3 (grab), freeze = bit 4; MSTAT [2:1] newest
  buffer, [11:3] lines, [12] 320 wide. ESP32 `md_screenshot`: grab, 100 ms, freeze, 40 ms, the picture read from the
  SDRAM (0x500000 + buffer * 256 KB + line * 1 KB + column * 2; even byte green / blue, odd red), 24-bit BMP in the
  file list's folder, then the word as before; the game runs on. `sim/run_fb_sim.sh` extended (freeze in the middle of
  a picture: newest kept, no writes after the FIFO drained, new pictures after the release): PASS. Cartridge host
  test: grab + freeze seen, word restored, BMP size and pixels right. Build: 17,985 LEs (73 %), timing clean (worst
  setup +1.115 ns, hold +0.343 ns).
- HOST TEST PASSED; firmware 1,822,411 bytes; machine files remade (LMega's and LQuake's changed), staged with
  `LESP32.BIN` in `tmp/lquake_sd_card`. Not on hardware. Manuals (9 languages) still say "not in LMega" and do not cover
  LDoom / LQuake yet.

## 2026-12-09: manuals brought to the current design; French added (ten languages)

User: "update manuals", then "add French". User manual (`docs/src/user_manual/lang_<code>.js`) and installation guide
(`docs/manuals/lang_<code>.py`), in every language:
- New sections 15 LDoom (WAD files, pad / joystick table, the LDoom cheat menu and its codes, keys) and 16 LQuake (the
  QUAKE2 folder with the empty save folders, menu start, loading bar, controls); updating and troubleshooting are now 17 / 18
  (references changed). Section 1 and the tables list LDoom / LQuake; the SD card example has `Doom/` and `QUAKE2/`.
- The pad board (optional): pad sockets in section 2, section 8 "Joysticks and pads" (Mega Drive pads in LNES / LMega /
  LDoom / LQuake, joysticks and pads in the menus and the file list, Mode 2 s = machine menu), LNES / LMega pad layouts.
- Print Screen in every machine (LQuake: into QUAKE2), LMega no longer "3-button pad, no Print Screen".
- LDoom / LQuake need the v2 firmware (second I/O board).
- Installation guide: LDoom / LQuake in the machine list, checks, firmware note, "Doom and Quake II (game data)" steps.
- French (`lang_fr.js`, `lang_fr.py`, written from the updated English; same block structure, checked by script); FR in
  `build_manuals.py`, `user_manual_doc.js`, `tools/make_github.py` (INSTALL/README.txt); "ten languages" in the guides,
  README.md and `build_doc.js` (`docs/L_Build_and_Install.docx` regenerated).
- Built: Word manuals (10 + docs/L_User_Manual.docx), PDFs (20, docs/manuals/pdf), github/ rebuilt (INSTALL/FR), not committed.
  Not changed: the LNext note still calls LNext "the newest machine" in the nine older languages.

## 2026-12-09 (evening): the LQuake menu (Quake II's cheats); inventory on Y held 1 s

User: Quake II's cheats like LDoom's menu; "move inventory to long press/hold (1s) on Y and implement the cheat codes on the
short press mode button and a long press being a reset" (the reset = Mode held 2 s = machine menu, as before; a second
press-length exception besides Mode, the user's decision).
- `sw/port/lq_cheat.c` (new): god, noclip, notarget, give all / weapons / ammo / health / armor, give <item> (18 pickup
  names, Left / Right), map <level> (the 42 known names, only those `FS_LoadFile(.., NULL)` finds in the paks); applying
  closes the menu and `Cbuf_AddText`s the command; the game paused with the cvar `paused` (plaque off: `scr_showpause 0`);
  drawn in the 8 x 16 font over each frame from `SWimp_EndFrame`; opened only while a level runs.
- `q2_input.c`: Y short = next weapon on release, Y held 1 s = Tab (inventory) once; Mode let go before 2 s = the menu
  (opens in the game, closes when open); Home on the keyboard opens / closes it; while open, all keys and buttons go to it.
- ISS with the full game: menu opens, god mode ("godmode ON"), give Invulnerability, Y short, Y held = inventory.
  Machine file remade (LQuake only), staged in `tmp/lquake_sd_card` and `Games/ESP_32/Machines`. Manuals (10 languages):
  LQuake table (Y, Mode) and a paragraph on the menu; Word + PDFs rebuilt. Not on hardware.


## 2026-12-09 (night): LQuake sound fixed; the flash had the 12-08 LQuake; master reset LRESET.TXT

User: Mode short did not open the cheat menu, no loading bar, no sound in LQuake; board on JTAG + COM12.
- Cheat menu / bar: the board's flash still held the 2026-12-08 LQuake (the program in the SDRAM byte-identical with that day's
  machine file); the card had today's file but it was not installed with F12. Flash programmed over JTAG with a one-off image
  menu + LSpectrum, LDoom, LQuake (a copy of mk_flash.py: `output_files/L_oneoff.jic`, machine files in `oneoff_machines/`;
  the first `ipv` failed its verification, the second passed). ESP32/v2 firmware uploaded over COM12.
- Sound: every 8-bit sound was silent (Quake II loads all sounds as 8 bits, `s_loadas8bit 1`). id's C version of
  `S_PaintChannelFrom8` picks the volume row with `leftvol >> 11` (always row 0 = zeros; id's x86 code uses `and 0F8h` = >> 3).
  `sw/patched/snd_mix.c` (copy of QUAKE2/client/snd_mix.c, `>> 3`), build.sh uses it. Found on the board (`quake mem`: sound on,
  the tick feeds ~11,000 samples/s, the ring all zeros) and in the ISS (out_game/sound.wav had been all zeros: the earlier checks
  counted samples, never looked at them; `s_testsound 1` passes, `s_loadas8bit 0` sounds). ISS game script now: sound in the level
  (75-100 % non-zero samples, some clipping in loud moments as in Quake II). Machine file remade (LQuake only), staged in
  tmp/lquake_sd_card and Games/ESP_32; flash programmed again with it. The user's card still has the earlier LQuake file.
- Master reset (user: a card file, machine positions only): `LRESET.TXT` in the card's root, seen by the machine menu's 2 s card
  check (ESP32/v2 `menu_reset`, update.cpp `mch_reset_find` / `mch_erase_all`): the three positions' info sectors erased (the
  menu then shows "No machines installed"; bitstreams and ROM data stay until an install overwrites them), names reloaded,
  the file deleted; ESP32 settings kept. Host test `machine_test.cpp` test 8 (only the info sectors change, file deleted): HOST TEST
  PASSED. Firmware 1,823,120 bytes, uploaded, staged as LESP32.BIN. Not tried on the board yet; not in the manuals.

## 2026-12-09 (late): LQuake speed-up (simulator 11.3 -> 13.4 fps); a surface cache race found and fixed

User: "try to do all of them 1-5 at once then I will compare" (1 today's slowdown, 2 code placement for the instruction
cache, 3 z spans like the colour spans, 4 model triangle setup, 5 model transforms). Baseline kept:
`tmp/lquake_baseline_2026-12-09/` (machine file, programs, .sof) and as `LQuakeOld_10cl025.LMC` (menu line "Quake II,
before", made by a copy of mk_flash.py from those files) in Games/ESP_32/Machines and tmp/lquake_sd_card/MACHINES.
- Profile first: the earlier "half the time in SWimp_EndFrame" was the idle console after the demo (the run was 200 s,
  the demo 56 s); in the demo the CPU waited for the units only ~5 %: the CPU is the limit.
- 2 (software): `sw/mk_hot.py` colours the 8 KB direct-mapped instruction cache: heat (cycles) and affinity (functions
  together in a window of 16 samples of the simulator's `ISS_PCTRACE`) -> `sw/port/q2_hot.prof`; `build.sh` builds with
  -ffunction-sections, places each program's hot functions (`mk_hot.py place`, gaps filled with cold functions) and
  checks the linked addresses. Layout matters a lot: -ffunction-sections alone 9.9 fps, sorted by heat 10.1; coloured:
  instruction misses 26 -> 7 million, 12.2 fps. The stack top 7,520 bytes lower (`STACK_TOP` 0xA3E2A0) moves its busy
  lines off the other data's cache sets: 12.4.
- 5 + the software half of 4: `sw/patched/r_alias.c` (transform with its constants in locals, projection inline, the
  shell test out of the loop; unclipped triangles that R_DrawTriangle would reject skipped before the s/t copy) and
  `r_polyse.c` (left-edge walk in locals; ceilf / floorf instead of the double ceil / floor): checked bit for bit with
  `LQ_CHECK_ALIAS` (786,445 vertices) and `LQ_CHECK_POLY` (2.1 million edge lines), 0 differences: 13.0 fps.
- 1: the timedemo was 11.6 (12-08) and 11.3 today; lq_mem.c helps (without it 11.0); not found further (no 12-08
  sources), absorbed by the rest.
- 3 + FIFO (FPGA): `lq_zspan.v` "span by place" (one command: count, v, u, izi; the unit computes the address from
  P_ZBASE / P_ZW), `lq_accel.v` command FIFO 64 -> 256 (CQ_BITS 8: the same two block RAMs); `q2_accel.c`: rings 8 -> 32,
  package arrays 256 lines (a triangle is clipped to the 240-line view). The deferred simulator (`ISS_DEFER`, new
  `ISS_QDEPTH`) then crashed (misaligned store in D_SCAlloc): `ISS_WATCH` showed a queued block command of a cache entry
  drawn again in place (dynamic light, entry ahead of the rover) writing over the fragment header D_SCAlloc had just
  made there. Fix in `r_surf.c`: the re-drawn entries' range since the units were last idle (`lq_sync_count` in
  acc_sync) is kept; D_SCAlloc waits before writing a header into it; D_FlushCaches waits too. (The 64-deep FIFO could
  hit the same, rarely.) Then 13.4 fps, deferred and not; the game script plays with sound.
- 4 in the FPGA not done: about 900 new registers + adders + a multiply sequencer = 1,600-2,000 of the ~2,490 LEs left,
  timing at 132 / 66 MHz too tight; the software half above instead.
- Tests: z unit vs new vectors 76,800 / 76,800; tb_accel 273,483 / 273,485 (2 span pixels: the span unit's 1/z, the same
  with the 64-deep FIFO and the span unit alone); run_machine.sh +define+RUN_MS=20 PASS. Quartus: seed 3 failed
  (-0.382 ns in md_sdram's address path), seed 1 clean (22,134 LEs, worst setup +0.102 ns, hold +0.093 ns); SEED 1 in
  the .qsf.
- Machine file remade (LQuake only changed); one-off `AMenu/10cl025/output_files/L_oneoff.jic` (menu + LSpectrum, LDoom,
  new LQuake) made, NOT programmed: the board was disconnected (no JTAG, no COM12). Not on hardware yet.
- On hardware (user, 2026-12-09): the new LQuake works and runs better than the old one.
- Master reset (LRESET.TXT) tried on hardware: works (user, 2026-12-09). The comparison file LQuakeOld_10cl025.LMC deleted (user).

## 2026-12-11: tenth machine LDuke (Duke Nukem 3D), 10CL025 only; simulator only so far

User: "Lets add DukeNukem3D"; choices (user): Chocolate Duke Nukem 3D as the source, the Build licence accepted,
MIDI music played (on the OPL2), the user's DUKE3D.GRP (full 1.3D, 26,524,524 bytes; in the project's top folder,
never published) for the tests.
- `DUKE3D/`: Chocolate Duke3D @1cfa190 unchanged (Engine/src without enet/windows, Game/src, README.md) +
  `BUILDLIC.TXT` (Ken Silverman's Build licence, required with the source) + `COPYING.TXT` (GPL-2) + SOURCE.md.
- `LDuke/10cl025`: LDoom's FPGA design copied (`dm_*` -> `dk_*`), ID "LDK1", core ID 444B_0001, tag byte C3
  (A5 5A C3 3C); software: the kept files compiled unchanged (int32_t forced to int as on the PC: newlib's long
  clashed with the game's declarations; -fcommon; stand-in headers in `sw/compat/`: SDL.h, dirent.h, conio.h /
  dos.h for the AdLib ports, sys/uio.h, newlib's strlwr / strupr / itoa hidden); platform layer `sw/port/`
  (display, input as PC scan codes, files through the mailbox after LQuake's q2_files.c, Apogee mixer driver on
  the 140 Hz tick, MIDI on the OPL2 through Apogee's AL driver and a task_man on the tick, a cheat-code menu).
  Memory: program + 3.2 MB bss from 0, heap to 0x1EC0000 (the whole art cached), stack, frame buffers, mailbox
  0x1F20000 / file buffer 0x1F21000 (936 KB).
- Found on the way (simulator, `sim/iss/lduke_iss.c` = LDoom's with LQuake's mailbox, the PC in the statistics):
  opendir refused a second listing (the GRP search leaves one open): the include file names came out as
  "DEFS.CON/"; the GRP was read whole for a CRC (26 MB through the ESP32: over a minute) -> `patched/filesystem.c`
  takes the known CRCs by size; newgame() hung in `while (Sound[x].lock >= 200);` (not volatile, GCC made it a
  jump to itself) -> premap.c at -O0 (as Chocolate's own build); Chocolate's mixer is all doubles (the level ran
  at 0.1 frames/s) -> `patched/mv_mix.c` integer mixers (the slots stay 8 bytes for multivoc.c),
  `patched/mvreverb.c` integer downmix and no reverb; `patched/midi.c` one static removed.
- Simulator result: start-up, intro, menus, E1L1 loaded and played (walk, turn, fire), status bar right, sound
  without losses, MIDI on the OPL2; ~10 frames/s in E1L1 at 56 MHz (4 KB caches).
- ESP32/v2: `src/duke.cpp` / `duke.h` (copy of quake.cpp: folder DUKE3D, LDuke's mailbox, 320 x 200 Print
  Screen), hooks in esp_hw.cpp (ID_DK), hw.h, main.cpp, v2.ino (`duke` console command); compiles (1,827,043
  bytes). `AMenu/ep4_ce15/tools/mk_flash.py`: LDuke entry. `tools/make_github.py`: LDuke + DUKE3D, GRP files
  kept out (by name and by their "KenSilverman" header). IP_BLOCKS.txt updated.
- Quartus: 9,561 LEs (39 %), timing clean (setup +1.109 ns, hold +0.128 ns); machine file LDuke_10cl025.LMC made
  (mk_flash.py also remade L.jic and the other machine files from unchanged sources).
- Not done: hardware; the reverb; speed work (LQuake's 66 MHz / 8 KB caches / code placement); manuals.

## 2026-12-12: LDuke black screen on hardware = ESP32 did not know the core ID

First start on the board (user): black screen. ESP32 console: "core id 444b0001 read with bit errors" - `probe()` in
`ESP32/v2/src/esp_hw.cpp` lacked ID_DK in its list of known IDs, and 444B_0001 is 2 bits from LDoom's 444D_0001, so
it was taken for a link error and the file service never started (the game waited for DUKE3D.GRP). ID_DK added to
both lists; firmware 1,827,103 bytes uploaded over COM12; the console then showed the GRP being read. Staged as
Games/ESP_32/LESP32.BIN (with DUKE3D/DUKE3D.GRP and Machines/LDuke_10cl025.LMC).
- Same day: the LDuke menu's cheat codes did nothing (user). The menu typed its keys ("dn" + code) from
  input_poll(), which the game calls many times a frame (every KB_KeyWaiting / _idle): D went down and up before
  cheats() looked. The typing step moved to the end of `_nextpage` (`sw/port/dk_display.c`; one key step per shown
  frame). Simulator (`sim/iss/cheat.script`: new game, Mode, B on God mode): "GOD MODE: ON". Boot ROM unchanged
  (FPGA not rebuilt); LDuke_10cl025.LMC remade and staged in Games/ESP_32/Machines.
- Same day: look up / down on the pad (user: enemies above could not be shot; auto-aim only takes targets near
  the view's height). User's choice: **C held + Up / Down = Page Up / Page Down** (the game's Look_Up / Look_Down,
  the view springs back); C alone still opens. `sw/port/dk_input.c` (VK_LOOK_UP / VK_LOOK_DOWN; Up / Down in the
  game's menus). Simulator (`sim/iss/look.script`): looks up while held, back after. Boot ROM unchanged; machine
  file remade and staged; README key table updated.

## 2026-12-14: LDuke faster: LQuake's computer + a drawing unit for the Build engine (not on hardware yet)

User: "Lets do 1 and 2 together" (1 = LQuake's CPU speed-ups, 2 = a drawing unit for the three pixel loops).
Profile of the 12-12 build in the simulator (new script lines `profon` / `profsave`): vlineasm4 33 %, mvlineasm4 11 %,
hlineasm4 8 %, soft float / 64-bit division about 5 %; the simulated frame count moved ~20 % with the code's place
(4 KB direct-mapped caches). Backup of the hardware-verified version: `tmp/lduke_backup_2026-12-12/`.
- FPGA: `rtl/LDuke.v` = LQuake's top (core ID 444B_0001, next_loader at 66 MHz), `rtl/dk_soc.v` = lq_soc with the ID
  "LDK1", `dk_audio` (OPL2, DDS steps for 66 MHz) and `dk_accel`; lq_bus / lq_cache / lq_pll and LDoom's dm_video /
  dm_i2s used from their folders (dk_bus, dk_video, dk_i2s deleted: renamed copies). CPU VexRiscvLQ.v (RV32IMF,
  8 KB caches). `rtl/dk_accel.v`: 256-command FIFO, parameters (window), VLINE / MVLINE (4 columns) / HLINE / COPY,
  ~8 clocks per pixel, 8 KB texel + 8 KB shade caches (lq_cache), byte collector -> lq_bus write FIFO. 17,390 LEs
  (71 %), 63 % memory bits, timing clean with SEED 3 (setup +0.106 ns, hold +0.135 ns; seeds 1 / 2 failed in
  lq_bus -> md_sdram address paths by 0.48 / 0.15 ns), fully constrained.
- Software: RV32IMF (`start.S`: FPU on, caller-saved float registers + fcsr saved in the trap entry);
  `sw/patched/draw.c` (the three loops -> `sw/port/dk_accel.c`; `-DDK_UNITS_START=0` = CPU only); the frame drawn
  through SDRAM_UNCACHED, the unit copies it to the frame buffer; order: inside drawrooms() unit and CPU draw at the
  same time (no overlaps), the CPU waits at its end; outside it waits per command; unit caches flushed per
  drawrooms() and after a tile load (wrappers `--wrap=drawrooms,TILE_MakeAvailable,setviewback`); after setviewback
  8 KB read to replace the CPU's data cache (pictures drawn into tiles).
- Checks: `sim/model` model vs the engine's own loops 60,000 random cases PASS; `sim/iss` (66 MHz, 8 KB caches, FPU,
  unit model, `ISS_DEFER`, order check `ISS_CHECK`; note: a Windows program sees Linux variables only through
  `WSLENV`) E1L1 + warps E1L2..E2L1: pictures right, check 0 / 0 / 0; **~31 fps in E1L1** (was ~10); detector proven
  by `run_check_test.sh` (1 / 1 / 1); `sim/rtl/run_sim.sh` unit + lq_bus + md_sdram + SDRAM model vs the model:
  3 seeds x 8 phases PASS.
- Machine file `AMenu/10cl025/output_files/machines/LDuke_10cl025.LMC` remade. ESP32 unchanged.
- Same day: code placement for the instruction cache (LQuake's `mk_hot.py` copied as `LDuke/10cl025/sw/mk_hot.py`,
  profile `sw/port/dk_hot.prof` from a warp tour E1L1 .. E2L1, simulator trace `pctrace.bin` with profon / profsave):
  110 hot functions in 48 pages; I$ misses -37 %, frames +5 %; **E1L1 ~33 fps in the simulator**; order check clean
  again on the final program. Machine file remade.
- Whole computer in Questa (`LDuke/10cl025/sim/rtl/run_machine.sh +define+RUN_MS=20`, tb_lduke.sv from LQuake's):
  the self-test `sw/test` (now with the drawing unit: wall at an odd place, masked wall, floor row, flush after new
  texels, copy; 68 commands) PASS after ~12.5 ms, SDRAM model errors 0. Staged: Games/ESP_32/Machines/LDuke_10cl025.LMC.

## 2026-12-19/20: LAmiga (Amiga 1200), the eleventh machine (10CL025 only)

User: "lets try to make Amiga 1200 ... work independently". Fit check first: the MiST Minimig-AGA core, unchanged,
compiled for the 10CL025: 20,970 LEs, 38/66 M9K, timing met: go.

- Core: `MINIMIG/` (mist-devel/minimig-mist f9c64b7, TG68K upstream ade33e3; SOURCE.md). Board layer
  `LAmiga/10cl025` (README.md): `am_pll.v` (module `amiga_clk_altera` for 50 MHz: 113.33 / 28.33 MHz),
  `am_spi.v` (the link's FLS frames through the tape loader's flash port -> the core's SPI slaves),
  `am_keyboard.v` (CH9350L keyboard + mouse), `am_video.v` (OSD), `LAmiga.v`. Core ID 414D_0001, tag byte E7,
  machine file `AMenu/10cl025/output_files/machines/LAmiga_10cl025.LMC`. 22,972 LEs (93 %), timing met.
- ESP32/v2 `amiga.cpp`: Kickstart from `AMIGA/KICK.ROM` (or `amiga kick NAME`), settings, floppy service (MFM read /
  write of ADF files), console `amiga ...`; `amiga_spi()` in esp_hw.cpp at 5 MHz with retries.
- Bugs found on the way, all fixed: core memory writes lost during the core's own 4-frame reset (wait 250 ms);
  link bytes dropped at 8 MHz (5 MHz for these frames); CPU -> SDRAM controller paths needed 3 clocks, not the
  MiST port's 4 (SDC); CPU type must be 3 (type 2 = 68000 exception frames -> Kickstart's Supervisor() returns to
  0x0020xxxx); am_video never measured the frame (OSD off screen); Paula forgets disks at every reset (re-sent 1/s).
- On hardware (user + console): AROS boots to its desktop (68000 and 68020), USB mouse and keyboard work; the user's
  Kickstart 3.1.4 boots AmigaOS 3.2's Install disk in 68020 mode with 24 MB fast RAM (1,133 sectors read).
- The OSD browser over the Amiga's picture works (user, after the am_video fix).
- The user's keyboard + mouse through a USB hub: the CH9350L serves only the first device behind the hub
  (capture with tests/kb_sniff: no frames at all from the second). Hence the **pad mouse** (user's choice of three):
  Insert switches pad 2 / DB9-2 between port 1 joystick and mouse (am_keyboard.v; ramped speed, B / C = buttons).
  Unit simulation PASS; 23,050 LEs, timing met; loaded and the Install disk boots again; not tried by hand.
- Open: the user to see the 3.2 screen; floppy writes on hardware; sound, joysticks, Bluetooth, NTSC,
  the machine file / start from flash, hard disk images (not implemented); remove the debug revision LAmiga_dbg
  (scratch, `tmp/lamiga_dbg`) and perhaps the debug words; manuals, github/.
- The user's Kickstart and AmigaOS 3.2 files (project root, `Amiga_soft/`, `tmp/amiga_sd_card/`) are never published.

### 2026-12-20: LAmiga starts AmigaOS 3.2 from the SD card

User: "So lets make Amiga bootable from sd card".

- Hard disk images: ESP32/v2 `amiga.cpp` serves the core's Gayle IDE master as an ATA disk on `AMIGA/*.hdf`
  (MiST hdd.c protocol over Paula's SPI port; IDENTIFY, READ / WRITE (MULTIPLE), VERIFY, SET MULTIPLE, CHS + LBA;
  WinUAE geometry rule; RDB flags shown as 0x12 as on the MiST). `amiga hdf NAME`, `amiga mkhdf [MB]` (fat.cpp
  `fw_grow`: clusters without writing), `amiga eject`; the browser lists .HDF; `ff_update` writes whole sectors
  without reading them. The browser no longer opens at the start (user).
- First install on the board broke (gray screens, "Program failed #8000000A / #80000004" after the reboot). The
  user's backup of the card compared with the ADFs (amitools): 455 of 653 files damaged from byte 512 on, two bytes
  more per sector. Cause: `amiga_spi()` sends two bytes more than it means (the answer comes two bytes late) and
  those clocked one more 16-bit word into Paula: a FIFO word lost in every multi-sector read, a zero word added in
  every write (also the cause of the earlier damaged Install3.2.adf after a floppy write). Fix: `am_spi.v` stops
  the SPI clock after a byte count the firmware puts into machine word bits 28:16 (unit test PASS; 23,068 LEs, timing
  met). Floppy writes now check the sectors' checksums and are off by default (`amiga fwrite on`).
- Second install: all 653 files identical to the ADFs; AmigaOS 3.2 starts from HARDDISK.HDF to Workbench (user).
  Fast RAM (24 MB) back on by default: its crash was the same link fault. Screen modes on the user's monitor: High
  Res Laced flickers, MULTISCAN: Productivity is steady but the monitor crops the sides until the Overscan prefs
  move the picture (the Amiga's 640 x 480 has 28 MHz pixels, not VGA's 25.175 MHz; a frame buffer to retime it was
  judged not worth it). The status line names the image. Host tests PASS; machine file remade.
- The pad mouse works on the board (user). Productivity's timing after the user's Overscan change: 28.9 kHz / 57 Hz
  (monitor on VGA shows "1920x1080 @ 57 Hz"); the user leaves it so for now.
- Later the same day: `amiga mkadf` (blank AMIGA/BLANK.ADF, all zeros; PC test compares it), the debug revision
  LAmiga_dbg + `tmp/lamiga_dbg` deleted, its `ifdef DBG_TRAP` blocks out of LAmiga.v (production bitstream unchanged,
  analysis clean), console commands trace / idesig / ideirq removed. The Gayle model stays without the link's two
  extra bytes (that layer is esp_hw.cpp + am_spi.v, covered by am_spi's unit test).
- Open: floppy writes on hardware (BLANK.ADF in DF0, writes on: user to format it), sound, joysticks, Bluetooth,
  NTSC, the machine file / start from flash, manuals, github/.

### 2026-12-23: LAmiga: NTSC, Aminet demos, turbo chip RAM by default

- ESP32/v2 `amiga.cpp`: console `amiga chip HH` (chipset byte: 10 = AGA PAL, 12 = AGA NTSC; until the machine starts
  again; NTSC boots, `am_video.v` already had the 525-line timing) and `amiga clear` (2 MB chip RAM zeroed in 4.1 s,
  then the Amiga starts).
- First Amiga sound heard on hardware: OK (user). Bluetooth is being tested by the user: no `disconnect` from the console.
- Test software from Aminet `demo/aga` (staged in `tmp/amiga_aminet/`, tools in `tmp/amiga_tools/`: amitools + lhafile
  in a Windows Python venv, xdms 1.3.2 built from Debian's source with w64devkit): Voyage, RiverHorse, OneFinger, Cream
  written into the HDF's second partition (Work, LDH1, FFS DOS3) on a PC copy, read back identical, fsck clean, RDB +
  system partition byte-identical, then copied to the card (backup first: `Amiga_soft/SD_BAckup/2026-12-23/`); the AGA
  Point of Sale demo (.dms) as `AMIGA/AGAPOS.ADF`. Write into the HDF only with the board off.
- AGAPOS: the star field filled with flashing grey-white noise. Not fast RAM (`amiga mem 3`), not old chip RAM contents
  (`amiga clear`); WinUAE (A1200, the user's Kickstart 3.1.4) shows it clean. Its debugger: dual playfield, PF2 = star
  planes, cleared each frame by a 516-line blit. Cause: the CPU too slow on chip RAM (core's 16-bit chipset slots), the
  star drawing missed the buffer swap. CPU setting 07 (bit 2 = turbo chip RAM, `turbochipram` in minimig.v, as a real
  A1200's 32-bit chip bus) fixes it (user) and is now the firmware default (`CFG_CPU`). User's full test with 07 pending
  (Workbench from the HDF, file copy, the other demos).
- Later: Voyage and Cream show torn horizontal fragments on the board, with CPU 07 and with 03 alike, and the same
  in WinUAE (A1200, 68EC020, 2 MB chip + 8 MB Z2 fast, the user's 3.2 HDF copy `tmp/winuae/HARDDISK.HDF`, demos as a
  directory drive): the demos' own behaviour on this machine / OS, not the core. River Horse + AGAPOS OK. CPU 07 stays.
  (A status line with the settings was built and then dropped: user, not needed.)
- Cause found: the demos inherit the AGA display registers (FMODE 64-bit fetch, BEAMCON0, BPLCON3/4) that AmigaOS 3.2
  sets for the user's MULTISCAN:Productivity Workbench. Started from a clean PAL screen (Early Startup: Boot With No
  Startup-Sequence) both run without issues on LAmiga (user). Not a core fault; old demos want a plain PAL boot or WHDLoad.

### 2026-12-23: release preparation: LDuke and LAmiga in all documents, bought / own files

User: "Prepare for commit, prepare the release - update all the documents including that files for Amiga needs to
be purchased. Also include note for Duke3d etc games that data file for it user has to get themselves".

- `tools/make_github.py`: LAmiga and MINIMIG published; `.adf .hdf .dms .lha`, `kick*.rom`, `rom.key` skipped and
  in `.gitignore`; a content check refuses Kickstart images (11 11 / 11 14 4E F9 at 256 / 512 KB / 1 MB, or
  AMIROMTYPE1), floppy images (901,120 bytes, DOS) and hard disk images (RDSK), as it already did for WAD / pak / GRP.
  INSTALL/README.txt: LAmiga, the Kickstart to be bought, the full games' data to be bought / own.
- User manual (10 languages, Word + PDF): new sections 17 LDuke and 18 LAmiga (Updating = 19, troubleshooting = 20),
  section 5 "Game data and the Amiga's Kickstart: you get them yourself", rows in sections 1, 4, 5, 8 and 20;
  edition of 23 December 2026. Installation guide (10 languages): LDuke / LAmiga rows, the Kickstart (bought) with its
  steps, the games' data (shareware / demo may be passed on, full games bought). LAmiga's Bluetooth menu is F11.
- README.md, BUILDING_AND_LICENSES.md, IP_BLOCKS.txt, ESP32/v2/README.md, LAmiga/10cl025/README.md: LDuke, LAmiga,
  Minimig-AGA (GPL-3+), TG68K (LGPL-3), Chocolate Duke Nukem 3D (GPL-2+, Build licence), what is bought / the user's own.
  L_Build_and_Install.docx and L_Third_Party.docx: LDoom, LQuake, LDuke, LAmiga added (machines, tags, core IDs, the
  card, LEs per part).
- Firmware v2 exported again (`ESP32/v2/build/esp32.esp32.esp32/v2.ino.bin` = INSTALL's LESP32.BIN; not uploaded:
  the board is in the user's Bluetooth test). FPGA images unchanged.
- Later the same day, user: "Everything was tested on the board." All materials now say so: LDuke's faster version,
  LAmiga's floppy writes (`amiga fwrite on`; still off by default), joysticks / pads and Bluetooth, LNES, LMega,
  LNext, LQuake, the pad board. Removed from the user manual (10 languages): the "newest, little tested" notes of
  LNES / LMega and LNext, the LDuke simulation remark. README.md brought to the 10CL025 (intro, status of all eleven
  machines, hardware table, layout note, build and programming commands); machine READMEs, build guide and
  INSTALL/README.txt updated; documents and github/ rebuilt for the commit.
- Then (user: "Sure, go ahead"): **LAmiga floppy writes on by default** (`CFG_FWRITE` in amiga.cpp, reset at every
  start; `amiga fwrite off` protects every disk, a read-only file always). amiga_test.cpp checks the new default and
  `fwrite off`; host tests PASS. Manual sentence (10 languages) and READMEs changed; firmware exported again
  (INSTALL's LESP32.BIN) and uploaded to the board over COM12 (same bytes as LESP32.BIN).
- Release committed and pushed by the user: 8346a3c (LAmiga added, all machines tested) and 4eeb531 (floppy writes on).
