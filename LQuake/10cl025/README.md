# LQuake — Quake II on the 10CL025 (10CL025 only)

id Software's Quake II (version 3.19, `QUAKE2/`, unchanged) on LDoom's machine (`LDoom/10cl025`) with an RV32IMF
CPU and four drawing units in the FPGA. Started 2026-12-07; **runs on hardware since 2026-12-08** (the demo plays with all four units; played by hand: not yet).

- CPU: VexRiscv RV32IMF (`VEXRISCV/VexRiscvLQ.v`), 8 KB instruction and data caches, **66 MHz**.
- SDRAM side: 132 MHz, CAS latency 3 (LMega's `md_sdram.v`, unchanged), LDoom's bus scheme (CPU at half the SDRAM clock).
- Picture: Quake II's 320 x 240, shown doubled as 640 x 480 @ 60 Hz (LDoom's `dm_video.v` with its geometry parameters).
- Sound: Quake II's own mixer, 11025 Hz mono, into the sound FIFO from the 140 Hz tick interrupt; Bluetooth as every machine.
- Files: the ESP32 reads and writes the game's files in the card's folder `QUAKE2` (`ESP32/v2/src/quake.cpp`).
- Build 2026-12-09: **22,134 LEs (90 %), 65 of 66 M9K**, fitter seed 1; timing clean in all corners
  (worst setup +0.102 ns at 132 MHz, slow 100 °C; worst hold +0.093 ns, fast corner).
- Speed (instruction set simulator, timedemo `q2demo1.dm2`, 66 MHz): **13.4 fps** (2026-12-09; 11.3 before the
  speed-up of that day; software only: 6.5 fps). The CPU's own work is the limit.
- Speed-up 2026-12-09 (each step measured in the simulator): the hot functions placed in the program so they collide
  least in the 8 KB direct-mapped instruction cache (`sw/mk_hot.py`: instruction misses 26 -> 7 million, 11.3 -> 12.2
  fps); the stack top 7,520 bytes lower (`STACK_TOP` 0xA3E2A0: its busy lines off the other data's cache sets, 12.4);
  the model vertex transform and the left-edge walk with their values in locals, back faces skipped before the s/t
  copy, `ceilf` / `floorf` (`sw/patched/r_alias.c`, `r_polyse.c`; checked bit for bit against id's code with
  `LQ_CHECK_ALIAS` / `LQ_CHECK_POLY` builds, 13.0); the command FIFO 256 deep and a z span as one command with the
  address computed by the unit (13.4).

## The drawing units (`rtl/lq_accel.v`)

Quake II's software renderer spends its time in four loops; each is a unit that the CPU feeds with 64-bit commands
(registers ACC_LO / ACC_HI, `sw/common/lquake_hw.h`) through one 256-entry FIFO (the two block RAMs' full depth):

| Unit | Replaces | What it does | Size alone |
|---|---|---|---|
| `lq_span.v` | `D_DrawSpans16` | world spans: each span's start from the surface's gradients, perspective (1/z: 512-entry table + one Newton step, one shared multiplier, a 2-stage float adder) every 8 pixels, texels through an 8 KB cache | about 4,500 LEs |
| `lq_blocks.v` | `R_DrawSurfaceBlock8_mip0..3` | the surface cache: texture x lightmap through the colormap (held whole, 16 KB) | 1,515 LEs, 102 MHz |
| `lq_poly.v` | `R_PolysetDrawSpans8_Opaque` | model spans: span packages read ahead, z test, skin, colormap | (in the machine) |
| `lq_zspan.v` | `D_DrawZSpans` | the z buffer's spans; a span by place (count, v, u, start z in one command: the unit computes the address from the z buffer's place and width) | (in the machine) |

Shared memories (`lq_cache.v`: direct-mapped, 32-byte lines, flush by epoch): the 8 KB cache (span texels / model
skins), the 4 KB cache (block texels / the z buffer for models), the 16 KB colormap (loaded by the block unit, read by
it and the model unit). A cache is flushed when another unit takes it; a command waits until the other units are
idle, except that spans and z spans draw at the same time (no shared memory). The units' writes go into `lq_bus.v`'s own posted write FIFO; their line reads wait until it is
empty. The infrared goggles' models are drawn by the CPU.

Registers: ACC_LO / ACC_HI (0xD0 / 0xD4) a whole command; the parameter window (0x80 .. 0xCC: parameter n of the unit
the last ACC_HI addressed, one write); ACC_SPAN (0xD8) a span in one write. The CPU side (`sw/port/q2_accel.c`):
per surface its gradients and constants, per span one write (a z span: one command); lightmaps and span packages go through rings of 32 buffers
(the units may still read the buffers of queued commands: a block command takes at least 12 FIFO places, a model triangle part at least 14, so at
most 21 buffers wait in the FIFO); a cache entry drawn again in place (a dynamic light) may still have block commands queued, so the surface
cache allocator waits for the units before it writes a header into such an entry (`sw/patched/r_surf.c`);
the CPU waits for the units before it draws itself (particles, alpha surfaces, sprites, beams, the 2D screen) and
flushes the model unit's z cache after that; the z buffer is reached uncached.
The units run behind the FIFO, often many commands after the CPU sent them: the CPU never changes memory a queued
command still reads. A model triangle with two right edges is drawn in two parts; its second part goes to the unit as
a copy in the next ring slot (`sw/patched/r_polyse.c`), because the first part's end mark lies in the package the
second part starts with.

## Memory (SDRAM, 32 MB)

| Address | What |
|---|---|
| 0x000000 | the program (0.81 MB code + data, copied from the flash by the boot ROM), then its bss (8.9 MB, Quake II's static arrays) |
| up to 0xA3E2A0 | the stack (below STACK_TOP; 7,520 bytes below 0xA40000 for the data cache) |
| 0xA40000 | the start-up text screen (320 x 240) |
| 0xA60000 / 0xA61000 | the ESP32 mailbox / file buffer (636 KB) |
| 0xB00000, 0xB20000, 0xB40000 | the three frames (written uncached) |
| 0xB60000 .. 0x1800000 | the C library's heap (the z buffer (uncached), the surface cache, Quake II's zone memory) |
| 0x1800000 .. 0x2000000 | the hunk (models, sounds, the map; `q2_sys.c`) |

## Folders

| Path | What |
|---|---|
| `LQuake.qpf/qsf/sdc` | Quartus project (from LDoom's: same pins) |
| `rtl/` | `LQuake.v` top, `lq_soc.v`, `lq_bus.v`, `lq_accel.v` + the units, `lq_audio.v`, `lq_pll.v`, `lq_boot.hex` |
| `sw/build.sh` | the boot ROM (`rtl/lq_boot.hex`), the game (`../lquake_rom.hex`, `build/lquake.bin`), the timedemo (`build/lquake_td.bin`); each program's hot functions placed by `mk_hot.py place` before it is linked, the addresses checked after |
| `sw/mk_hot.py`, `sw/port/q2_hot.prof` | the instruction cache colouring: `profile` (from a simulator run with `ISS_PROF_FROM` and `ISS_PCTRACE`) makes `q2_hot.prof` (heat and affinity of the hot functions), `place` the linker lines, `check` compares |
| `sw/common/lquake_hw.h` | memory map, registers, mailbox, the flash image (machine byte 0x99, tag A5 5A 99 66) |
| `sw/port/` | the port: system, files (mailbox), video, input, sound, the units, the loading bar (`lq_load.c`, `lq_sv.c`), word-wide `memcpy` / `memset` (`lq_mem.c`); LDoom's trap / console / time |
| `sw/patched/` | copies of eight Quake II files with LQuake's changes (`#ifdef L_HW`, the old evaluation's `L_ACCEL`; `snd_mix.c`: id's C mixer read the volume row with `>> 11`, always row 0 = silence, now `>> 3` as id's x86 code) |
| `sim/iss/` | instruction set simulator (`iss_q2.c`, `run.sh speed CARD` / `run.sh game CARD SCRIPT`) |
| `sim/rtl/` | unit testbenches + `tb_accel.sv` (all units, bus, SDRAM model); `run_sim.sh` |

## Building

1. `sw/build.sh` (RISC-V gcc from xPack, through cmd.exe). For a test, `LQ_DEFS=-DLQ_UNITS_START=n sw/build.sh`
   makes a game whose `lq_units` starts at n (default 15; see Tests).
2. Quartus: `quartus_sh --flow compile LQuake` in this folder.
3. The machine file: `python3 tools/mk_flash.py` in `AMenu/10cl025` makes `output_files/machines/LQuake_10cl025.LMC`.

## The SD card

The machine file in `MACHINES/` (installed with F12 in the machine menu), and the folder `QUAKE2`:

```
QUAKE2/baseq2/pak0.pak            the demo's (from id's Quake II demo, 49,951,322 bytes) or the full game's
                                  (3.20: 183,997,730 bytes, with pak1.pak and pak2.pak beside it)
QUAKE2/baseq2/save/current/       empty folders: the saved games (the game cannot make folders)
QUAKE2/baseq2/save/save0 .. save14/
QUAKE2/baseq2/scrnshot/
```

Settings (`config.cfg`) and saved games are written by the game, `lqload.txt` by the loading bar. The paks are
never part of the repository.

## Loading

The game reads its files through the ESP32's mailbox. Quake II's `fread` goes to the port's `lq_fread` (`q2fix.h`):
a lump of 4 KB or more is asked for exactly and copied a word at a time from the transfer buffer straight into the
game's memory; small reads go through a 16 KB piece; file sizes are remembered (the pak is opened for every file in
it). The ESP32 keeps the open pak's cluster chain as a list (`ff_map` in `fat.cpp`), so a read anywhere in it needs
no walk along the chain. `memcpy` / `memset` are the port's word-wide ones (the C library's are byte loops).
Start of the demo in the ISS: 1,903 requests / 23.4 MB before, 637 / 20.3 MB after; the CPU's part of the loading
16.6 s before, 6.5 s after (the card and the link come on top on the board).

The game starts with its main menu (`+menu_main` on its command line in `q2_sys.c`): no attract demo at the start.
Esc / Start closes and opens the menu; the console key (`) while no game runs starts Quake II's demo loop.

While the screen is off for a loading (the start, every "loading" plaque) a bar is drawn near the bottom of the
picture (`lq_load.c`). Each loading is known by the server's map name ("startup" for the start); its bytes are kept
in `QUAKE2/baseq2/lqload.txt`, so the next loading of that map shows per cent; the first one shows the megabytes read
and a block moving along the bar.

## Controls

Keyboard as on a PC (Quake II's own keys; F3, F12 and Print Screen are the ESP32's). Print Screen saves the picture
on the screen (320 x 240, 256 colours) as `QUAKE2/SCRNnnnn.BMP`: the game waits before its next frame (MCTL bit 29)
while the ESP32 reads it (the block at `SHOT_BASE`, as LDoom's). Joysticks and pads (all four):
Up / Down forward / back, Left / Right turn, B / DB9 button attack, C jump, A crouch, X / Z strafe, Y short (on
release) next weapon, Y held 1 s inventory, Start = Esc (menu), Mode short = the LQuake menu, Mode 2 s = the machine
menu; in the menus B = Enter, C = Esc.

**The LQuake menu** (`sw/port/lq_cheat.c`; a pad's short Mode, or Home on the keyboard, while a level runs): Quake II's
cheat commands as a list (god, noclip, notarget, give all / weapons / ammo / health / armor, give one item, map to a
level found in the paks); choosing one closes the menu and puts the command into Quake II's command buffer (as typed in
the console; allowed in single player). The game is paused meanwhile (cvar `paused`, its plaque hidden with
`scr_showpause 0`); the menu is drawn over each frame in `SWimp_EndFrame`. Checked in the ISS with the full game.

## Tests (2026-12-08)

- Units against Quake II's own drawing (`sim/rtl/run_sim.sh vectors CARD`, then `span`, `blocks`, `poly`, `zspan`;
  vectors logged by the ISS from the timedemo): spans 99,482 / 99,484 pixels (2 differ in the last bit of the 1/z
  table), surface blocks 601,456 / 601,456, model spans 60,780 / 60,780 bytes, z spans 76,800 / 76,800.
- All four units through `lq_bus`, `md_sdram` and the SDRAM model at 132 MHz (`run_sim.sh accel 3`): 274,737 / 274,739
  bytes in 12 phases (the 2 = the spans' known pixels).
- The whole computer (`run_machine.sh`): the boot ROM loads the self-test (`sw/test`) from the flash model; it checks
  the memory, the registers and the span and z span units through the real registers (whole command, parameter
  window, one-write span): PASS, no SDRAM model errors.
- The ESP32's memory path and the frame fetch (`sim/rtl/run_xlink.sh`): an SPI master sends 1 KB memory frames at
  8 MHz as the ESP32 does, through the real `esp_link` / `tape_loader`, `LQuake.v`'s bridge (its own lines) and
  `lq_bus` while the video fetches; every byte arrives, the link's error flag stays clear, reads come back right,
  every fetched picture line equals the frame (longest byte access 303 ns of the 1 us a link byte takes): PASS.
- The game in the ISS with the real interface (`sim/iss/run.sh game CARD game.script` / `save.script`): start, menus,
  a new game, walking, firing, sound, saving (console and menu; level files copied by listing the folder) and loading
  back to the saved place.
- The units behind a queue (`ISS_DEFER=1` for `iss_q2.exe`: the commands wait in a queue of the FIFO's depth as in
  `lq_accel` (`ISS_QDEPTH`, default 256), done when it is full or the CPU reads ACC_HI, so the CPU runs ahead of the
  units as on the FPGA; without it each command is done at once): the timedemo plays all 633 frames (13.4 fps), the
  game script plays with sound. The 256-deep queue first broke this way (a queued block command of a cache entry drawn
  again in place wrote over a new cache header): `ISS_WATCH=address` prints every change of a word by a unit command
  or a CPU store. Other simulator aids: `ISS_SHOTFLIPS` (frames by number), `imiss.bin` / `dmiss.bin` (cache misses per
  address), `ISS_PCTRACE` (for `mk_hot.py`).
- 2026-12-09: z unit vectors of the new command 76,800 of 76,800 z values right; `tb_accel` (all units, 256-deep FIFO,
  bus, SDRAM model) 273,483 of 273,485 bytes right: the 2 are two span pixels where the span unit's own 1/z lands one
  texel away from the C reference (the same in the span unit alone and with the 64-deep FIFO); whole-computer
  self-test (`run_machine.sh +define+RUN_MS=20`): PASS.
- ESP32 side: `ESP32_test/v2/test/run_host_test.sh` (LQuake: read at offsets, 300 reads anywhere in a pak of 6,144
  clusters, write, delete, list, long names).
- Loading (2026-12-09): `ISS_MBOXLOG=FILE` makes `iss_q2.exe` log every read request (time, file, offset, asked, got;
  `run.sh` passes extra settings in `ISS_EXTRA`, e.g. `ISS_EXTRA="set ISS_MBOXLOG=C:\\...\\reqs.log&& "`); the start
  and a new game with the demo's pak, the start with the full game's paks, save and load: all as before, with the bar.
- On the board (2026-12-08, LQuake over JTAG, the game from the flash): the demo plays and changes maps, the program
  in the SDRAM stays intact for 10 minutes with all four units drawing (`sim/hw/qwatch.py`); a frame read back
  through the ESP32 shows the game's picture. Debug aids: the ESP32 console's `quake` command (trace, `mem`, `text`,
  `fill`), the console variable `lq_units` (1 spans, 2 blocks, 4 models, 8 z spans: a cleared bit = the CPU draws it),
  `sim/hw/qwatch.py` (the program in the SDRAM against `sw/build/lquake.bin`, through COM12).

## Open

- Played by hand on the board (keys, pads, sound, saving), the speed on hardware.
- The model unit draws whatever span length a package gives; a negative one (never made by the game's own code) would
  run through the whole memory. A guard in `lq_poly.v` (no pixels for lcount <= 0) would need a new FPGA build.
- The instruction set simulator's LQuake additions (`sim/iss/iss_q2.c`, a PC tool) are not in the coding standard's form.
- 13.4 fps in the simulator (15 out of reach on this FPGA): the CPU (66 MHz, the renderer's edge and model code) is the
  limit; a faster CPU clock needs the SDRAM side faster too (the bus runs at twice the CPU's clock). Not done: the model
  triangle setup in the FPGA (about 1,600-2,000 LEs of the 2,490 left), the data cache colouring beyond the stack.
