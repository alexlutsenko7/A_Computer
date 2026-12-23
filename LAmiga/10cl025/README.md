# LAmiga — Amiga 1200

The eleventh machine of the L board, **for the QMTECH 10CL025 core board only** (about 23,000 logic elements; the
EP4CE15 has 15,408). It is a machine file (`LAmiga_10cl025.LMC`), installed from the SD card's `MACHINES` folder
(F12 in the machine menu); it is not in `L.jic`.

The machine is Minimig-AGA in its MiST port with the TG68K CPU, as unchanged copies:

| Part | Core | Licence | Folder |
|---|---|---|---|
| Chipset: Agnus / Alice, Denise / Lisa (AGA), Paula, two CIAs, Gary, Gayle; line doubler (amber) | Minimig-AGA, MiST port (van Weeren, Krajnc, Szombathelyi and others) | GPL-3 | `../../MINIMIG/rtl` |
| CPU 68000 / 68010 / 68020 | TG68K (Gubener), upstream 2025 version | LGPL-3 | `../../MINIMIG/rtl/tg68k` |

`../../MINIMIG/SOURCE.md` has the origin, the commits and the checksums. Ours are the PLL for the board's 50 MHz
oscillator, the ESP32's way into the core's SPI ports, the keyboard and mouse, the video output with the OSD and
the board top level.

## How it starts

An Amiga needs its Kickstart ROM, which is copyrighted and not part of this project: **it must be bought** (from
Hyperion Entertainment with AmigaOS 3.2 or 3.1.4, which come with the Kickstart ROM files, or with Cloanto's Amiga
Forever) or read from an Amiga you own. AmigaOS (Workbench) is bought as well. Games and demos: their authors'
terms (Aminet has free ones). It goes on the SD card:

```
AMIGA/KICK.ROM        the Kickstart (256 KB, 512 KB or 1 MB; an Amiga Forever ROM needs its ROM.KEY beside it)
AMIGA/*.adf           floppy images (901,120 bytes)
AMIGA/*.hdf           hard disk images (the first one found is the hard disk; "amiga mkhdf [MB]" makes HARDDISK.HDF)
```

On the MiST an ARM controller loads the Kickstart and serves the floppies; here the ESP32 does it
(`../../ESP32/v2/src/amiga.cpp`): it holds the CPU, sets the machine up (AGA PAL, 68020, 2 MB chip RAM, 24 MB fast
RAM, two drives), writes the Kickstart into the SDRAM at 0xF80000 (and 0xE00000), clears the vector table and lets
the CPU go. The browser (F12) opens in the folder `AMIGA`; Enter on an `.adf` puts it into DF0, Enter on an `.hdf`
makes it the hard disk (taken at the next start). The free AROS ROM
(`aros-ext.bin` + `aros-rom.bin` of an AROS m68k nightly, joined: 1 MB) works as well.

The CPU type is 3 (binary 11): TG68K's 68020 with the 68010's exception frames. Type 2 (68020 with 68000 frames)
crashes Kickstart 3.x in its `Supervisor()` code.
The CPU setting is 07: type 3 plus bit 2, the core's turbo chip RAM (`turbochipram` in minimig.v): the CPU
reaches chip RAM without waiting for the chipset's 16-bit slots, as a real A1200's 68020 does over its 32-bit chip
bus. Without it, demos timed for the A1200 overrun the frame: the AGA Point of Sale demo's star field filled with
noise (its blitter clear and the CPU's drawing missed the buffer swap); WinUAE showed it clean.

## The ESP32's link to the core

The core has SPI slaves for its controller: Paula (floppy tracks, the hard disk's task file) and userio (settings,
resets, memory writes, the OSD). The ESP32 reaches them through the link's flash stream frame (`FLS`, esp_link.v):
every byte goes through the tape loader's flash pass-through port, and `rtl/am_spi.v` turns that port into the
core's SPI bus (mode 3, the chip select chosen by the machine word's bits 1:0). The byte the core sent back arrives
two frame bytes later, so the firmware sends two bytes more than it means; `am_spi.v` stops the SPI clock after
the count the firmware puts into the machine word's bits 28:16 (in bytes; 0 = no limit). Without that limit the
two extra bytes clocked one more 16-bit word into the core: Paula's FIFO lost a word in every multi-sector hard
disk read and got a zero word in every write (the first AmigaOS install was damaged from byte 512 of each file
on). These frames run at 5 MHz (the other frames at 8 MHz): at 8 MHz a byte came early now and
then while the loader was still shifting the one before, and was dropped.

After a reset the core holds its own system reset for four frames (minimig_syscontrol.v), and memory writes in that
time are lost: the firmware waits 250 ms before it writes the Kickstart. Paula forgets which disks are in at every
reset of the Amiga (also its own), so the firmware tells it again every second.

Floppy tracks are sent as the Amiga's own MFM format (11 sectors of 1088 bytes and a gap, clock bits worked out),
sector after sector as long as the disk DMA asks; a written track is collected from Paula's FIFO, its sectors found
by their sync words, their header and data checksums checked, and written into the ADF file (a sector that fails
its checksums is refused and counted). Floppy writes are off by default: the disks are write-protected for the
Amiga until `amiga fwrite on`.

## Hard disk

The core's Gayle IDE port with its master drive, served as in the MiST firmware's hdd.c: Paula's SPI status word
says a command waits (task file registers read with command 0x80, data through Gayle's FIFO with 0xA0 / 0xB0,
status written with 0xF0). The firmware emulates an ATA disk on the `.hdf` file (`amiga.cpp`, `hd_*`): IDENTIFY,
READ / WRITE SECTORS and MULTIPLE (up to 16), VERIFY, SET MULTIPLE, INITIALIZE, CHS and LBA; other commands are
aborted. The geometry follows WinUAE's rule (63 / 127 / 255 sectors, 4 to 16 heads: a 512 MB image = 917 cylinders,
9 heads, 127 sectors). The image's sectors are found through the file's cluster list (`ff_map`), whole sectors are
written without reading them first. A read sends its data before the interrupt. As on the MiST, an RDB's flags are
shown as 0x12 in sector 0 (checksum adjusted).

AmigaOS 3.2 installs onto it from its floppies (HDToolBox partitions it, the installer copies; check against the
ADFs with amitools: all files identical) and then starts from it with the floppy drive empty (`amiga eject`; every
3.2 floppy has boot code, so a disk in DF0 starts first).

## Keys

The PC keyboard is the Amiga's keyboard (`rtl/am_keymap.hex`, made by `tools/mk_keymap.py`).

| Key | Function |
|---|---|
| left / right Windows key (Menu = right Amiga) | left / right Amiga |
| End | Help |
| Delete | Del |
| Num Lock, Scroll Lock | keypad ( ) |
| Caps Lock | Caps Lock (a lock, as on the Amiga) |
| Ctrl + left Windows + right Windows (or Menu) | the Amiga's reset |
| Insert | pad 2 / DB9-2 between joystick (port 1) and mouse |
| F12 | the ESP32's browser: floppy and hard disk images |
| F11 | Bluetooth audio menu (ESP32) |
| Ctrl+Alt+Del, KEY1 | back to the machine menu |
| KEY0 | reset everything (the ESP32 restarts and loads the Amiga again) |

The USB mouse is the Amiga's mouse (port 1). Joysticks: DB9-1 and pad 1 = the joystick port (port 2), DB9-2 and
pad 2 = port 1; pad buttons B / C / A = fire 1 / 2 / 3, X Y Z Start = the CD32 pad's other buttons. Port 2 needs
its fire button pressed once before it moves (the core's rule).

**Pad mouse:** Insert makes the port 1 joystick (pad 2, DB9-2) the mouse, and Insert again a joystick. The
directions move the pointer (100 steps a second, 1 count each at first, up to 6 after 0.8 s held), B = left
button, C = right button; the joystick port then sees nothing from it. It does not move while the OSD is open.

**USB hub:** the keyboard module (CH9350L) serves only the first device it finds behind a hub; the second one
sends nothing (seen with tests/kb_sniff, user 2026-12-19). A keyboard plugged straight into the board plus the
pad mouse works without a hub.

## Status (2026-12-23)

On the 10CL025 with the rev 2 I/O board (loaded over JTAG and started from the flash):

- AROS (free ROM + its boot floppy) boots to its desktop in 68000 and in 68020 mode; the USB mouse and keyboard work
  (user). The keyboard module had to see the keyboard plugged in again once before it reported keys.
- The user's Kickstart 3.1.4 (A1200, 46.143) in 68020 mode boots AmigaOS 3.2's Install disk; **AmigaOS 3.2 is
  installed on a 512 MB HARDDISK.HDF and starts from the SD card to Workbench, with 24 MB fast RAM** (user).
- Screen modes (user): PAL High Res (tall pixels: the 3.2 icons look stretched, as on a real Amiga), High Res Laced
  (flickers, as on a real Amiga), MULTISCAN: Productivity (640 x 480, steady; the monitor takes it for 640 x 480 at
  60 Hz and crops the sides until the Overscan prefs move the picture).
- The OSD browser (F12) shows the folder AMIGA over the Amiga's picture (user).
- The pad mouse (Insert: pad 2 / DB9-2 as the mouse) works (user).
- Sound through the audio socket works; NTSC (`amiga chip 12`) starts (user, 2026-12-23).
- AGA demos from Aminet: the AGA Point of Sale demo (needs the CPU setting 07, now the default) and River Horse run;
  Voyage and Cream run when the Amiga starts with a plain PAL screen (Early Startup: Boot With No Startup-Sequence).
  Started from a Workbench in MULTISCAN:Productivity they inherit its AGA display registers and tear, the same
  in WinUAE: not a fault of the machine.
- Floppy writes into an ADF (`amiga fwrite on`), joysticks and pads, and Bluetooth audio tested on the board (user,
  2026-12-23). Floppy writes stay off by default (the disks are write-protected for the Amiga until `amiga fwrite on`).

## Tests

- `../../ESP32_test/v2/test/amiga_test.cpp` (in `run_host_test.sh`): the firmware against a model of the core's two
  SPI ports: the Kickstart in memory, the settings while the CPU is held, the disk status; five tracks read,
  checked by `amiga_mfm.py` (an AmigaDOS decoder of its own: checksums, track and sector numbers, the MFM clock rule),
  and a written track checked in the ADF on the card image; the hard disk against a model of Gayle: IDENTIFY, CHS
  read, SET MULTIPLE + READ MULTIPLE (LBA), WRITE SECTORS read back, the slave refused, the status line's image
  name, `amiga mkhdf`. PASS. (The model does not have the link's two extra bytes.)
- `sim/run_sim.sh` (Questa): the whole board top level with the core, an SDRAM model with bursts of 4 at CAS latency
  3 (`sim/am_sdram_model.sv`) and the ESP32's link frames: the core's version through the tunnel, a 68000 test
  program as the Kickstart (PASS); `+define+KICK` runs a Kickstart file put into the SDRAM model (work/kick.rom,
  the user's, never in the repository); `+define+VIDEO` prints the video output's measurements. The simulation
  copies two core files with declarations moved up and gives the TG68K's signals start values (`sim/vhdl_init.py`),
  as the FPGA's flip-flops start at 0.
- On the ESP32's console: `amiga` (state, link errors, the floppy side, the hard disk with its last ATA commands,
  the last mouse frame), `amiga ins NAME`, `amiga eject`, `amiga hdf NAME`, `amiga mkhdf [MB]`, `amiga mkadf` (a blank AMIGA/BLANK.ADF),
  `amiga fwrite on|off`,
  `amiga kick NAME`, `amiga cpu HH` (default 07), `amiga mem HH`, `amiga chip HH` (chipset: 10 = AGA PAL, 12 = AGA NTSC; until the machine starts again), `amiga clear` (chip RAM zeroed, the Amiga started again), `amiga reset`, `amiga test` / `sum` (68000 test programs),
  `amiga watch` (the power LED), `amiga dbg` (the FPGA's debug words: bus address, bus cycles, CPU clock enables,
  lines, the last instruction fetch, exec's alert code).

## Build

```
cd LAmiga/10cl025
python3 tools/mk_keymap.py                 # only after a key change: rtl/am_keymap.hex
quartus_sh --flow compile LAmiga
cd ../../AMenu/10cl025 && python3 ../ep4_ce15/tools/mk_flash.py      # output_files/machines/LAmiga_10cl025.LMC
```

## Files

| Path | Role |
|---|---|
| `LAmiga.qpf/.qsf/.sdc` | Quartus project (top `LAmiga`); the CPU core's paths into the SDRAM controller have three clocks (the core's own constraints allowed four, which let 29 ns paths pass) |
| `rtl/LAmiga.v` | board top level: PLLs, resets, remote update, keyboard / mouse, joysticks and pads, the loader with the ESP32 link, the CPU, SDRAM controller and chipset, sound, video, debug words |
| `rtl/am_pll.v` | the module `amiga_clk_altera` for the board's 50 MHz (113.33 / 28.33 MHz, the SDRAM clock) |
| `rtl/am_spi.v` | the link's flash pass-through port -> the core's SPI bus, clock stopped after the firmware's byte count |
| `rtl/am_keyboard.v` | CH9350L frames -> Amiga key events, mouse movements, loader keys |
| `rtl/am_video.v` | the core's line-doubled picture with the OSD, 4 bits per colour |
| `tools/mk_keymap.py` | USB key codes -> Amiga key codes (`rtl/am_keymap.hex`) |
| `sim/` | `run_sim.sh`, `tb_amiga.sv`, `am_sdram_model.sv`, `vhdl_init.py` |
