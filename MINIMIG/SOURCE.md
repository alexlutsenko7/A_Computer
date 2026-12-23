# MINIMIG: source and version

The Amiga of LAmiga (`LAmiga/10cl025`): Minimig-AGA in its MiST port, with the TG68K CPU.

- Origin: https://github.com/mist-devel/minimig-mist (Minimig by Dennis van Weeren; AGA chipset and the MiST
  port by Rok Krajnc; later work by Jakub Bednarski, Tobias Gubener, Sascha Boing, A. M. Robinson, Gyorgy
  Szombathelyi and others).
- Commit: `f9c64b7e3e539966fe9567c463f7cc541c3482db` (2020-11-14).
- TG68K (68000 / 68010 / 68020 CPU, Tobias Gubener): `rtl/tg68k` = https://github.com/TobiFlex/TG68K.C commit
  `ade33e3` (2025-03-24), newer than the minimig-mist submodule (`79d8e73`, 2020-03-17): its 68020 exception stack
  frame fixes are needed for Kickstart 3.1.4 (in 68020 mode the 2020 kernel crashed in exec's Supervisor(),
  2026-12-19). The kernel's new output `longword` is left unconnected by `rtl/soc/TG68K.vhd`.
- Copied unchanged on 2026-12-19: `rtl/minimig/` (all files), `rtl/soc/TG68K.vhd` and `minimig_defines.vh`,
  `rtl/clock/amiga_clk.v`, `rtl/io/i_sync.v`, `rtl/fifo/sync_fifo.v`, the six SDRAM files of the MiST build in
  `rtl/sdram/`, and `rtl/tg68k/`. Do not edit these files; put wrappers / changes outside this folder.
- Not copied: the MiST top level, `user_io.v` and `video_mixer.sv` (LAmiga has its own board top level, keyboard
  and video output), and the MiST PLL `amiga_clk_altera.v` (LAmiga supplies a module of that name for the
  board's 50 MHz oscillator, `LAmiga/10cl025/rtl/am_pll.v`).
- Licence: GPL-3 or later (`LICENSE`, the file headers); the TG68K kernel files `rtl/tg68k/` LGPL-3. The sources
  of a distributed bitstream must be offered.
- The Kickstart ROM is not part of this project: it is the user's own copy (Amiga Forever, or read from an
  Amiga), on the SD card.

## SHA-256 (first 16 hex digits)
```
8ceb4b9ee5adedde  LICENSE
d0f642fdebf05211  rtl/clock/amiga_clk.v
8ceb4b9ee5adedde  rtl/clock/gpl.txt
ee6fc4b2d787a192  rtl/fifo/sync_fifo.v
fc7ab5b2854d4f20  rtl/io/i_sync.v
01df34eff38292d7  rtl/minimig/agnus.v
3e1ecd8ea8a88d47  rtl/minimig/agnus_audiodma.v
c73f4403effe9f7a  rtl/minimig/agnus_beamcounter.v
aacab912f234e5b7  rtl/minimig/agnus_bitplanedma.v
3d2cff817379f8d2  rtl/minimig/agnus_blitter.v
7f13030dbdc9f076  rtl/minimig/agnus_blitter_adrgen.v
643aaef9aa574d44  rtl/minimig/agnus_blitter_barrelshifter.v
c360349591f63a7e  rtl/minimig/agnus_blitter_fill.v
476dcb16a5f8ba48  rtl/minimig/agnus_blitter_minterm.v
7e78907555caa3b9  rtl/minimig/agnus_copper.v
017463283858c4d0  rtl/minimig/agnus_diskdma.v
2ce33e78a551204b  rtl/minimig/agnus_refresh.v
a3aad953658790f7  rtl/minimig/agnus_spritedma.v
ad65e66012b83069  rtl/minimig/akiko.v
c3f1109b4c2f5f56  rtl/minimig/amber.v
0a152bdceb940e42  rtl/minimig/amiga_keyboard.v
6f0d1f2540c0acd3  rtl/minimig/cart.v
e8141ecaba21d7a4  rtl/minimig/cia_int.v
cd878fc76660d646  rtl/minimig/cia_timera.v
0bb0b6e1cb84c707  rtl/minimig/cia_timerb.v
a2cac8a809621175  rtl/minimig/cia_timerd.v
aac0c76b1d9c4f85  rtl/minimig/ciaa.v
337a10c19e33d88f  rtl/minimig/ciaa_ps2keyboard.v
5fd89f9fd72e1701  rtl/minimig/ciaa_ps2keyboard_map.v
acbe0697daa7297e  rtl/minimig/ciab.v
768f5868dfb6876a  rtl/minimig/debug.v
83e88509c4d773a0  rtl/minimig/denise.v
aa22be62d3f20c5b  rtl/minimig/denise_bitplane_shifter.v
521c7239eefb537a  rtl/minimig/denise_bitplanes.v
bb03de3c62086c9e  rtl/minimig/denise_collision.v
8c67a3f6ccaa2de6  rtl/minimig/denise_colortable.v
8ccb4b7ad12d51f4  rtl/minimig/denise_colortable_ram_mf.v
d4e064c3eb86956b  rtl/minimig/denise_hamgenerator.v
58c6e465488230d5  rtl/minimig/denise_hamgenerator_ram_mf.v
32ebd497784a8152  rtl/minimig/denise_playfields.v
d5662f811ef63357  rtl/minimig/denise_spritepriority.v
3ce9eafb99447657  rtl/minimig/denise_sprites.v
0b45d8a2426c326d  rtl/minimig/denise_sprites_shifter.v
d7dedd12ae2402e2  rtl/minimig/gary.v
fa4dd260ff4dfc54  rtl/minimig/gayle.v
ce615508679e9c18  rtl/minimig/gayle_fifo.v
803e2f48a0426593  rtl/minimig/minimig.v
b3db102ae4e25a42  rtl/minimig/minimig_bankmapper.v
f2ff9e90effde48f  rtl/minimig/minimig_m68k_bridge.v
fd4392bfc1b84d00  rtl/minimig/minimig_sram_bridge.v
ee777789c81a91af  rtl/minimig/minimig_syscontrol.v
9d012703b55b8986  rtl/minimig/minimig_version.vh
aae24cdd59ab6a7d  rtl/minimig/paula.v
f2ed4ab666814c08  rtl/minimig/paula_audio.v
af1254ec82ce4231  rtl/minimig/paula_audio_channel.v
5de0ca005125736f  rtl/minimig/paula_audio_mixer.v
272659efe2da41cb  rtl/minimig/paula_audio_sigmadelta.v
c48e6ad4cc6806b4  rtl/minimig/paula_audio_volume.v
9c27e8d5a70ee820  rtl/minimig/paula_floppy.v
134471c45bab9658  rtl/minimig/paula_floppy_fifo.v
48d06cfcd0e5ba93  rtl/minimig/paula_intcontroller.v
a5d22ac5b4833309  rtl/minimig/paula_uart.v
8e11288ac7140057  rtl/minimig/regs.vh
6150580590dbb01a  rtl/minimig/rga_decode.v
1f6806b334a4ec59  rtl/minimig/userio.v
76def439d55a439b  rtl/minimig/userio_osd.v
2594e43d0a4c038a  rtl/minimig/userio_osd_spi.v
bf712bb5e20f2a7c  rtl/minimig/userio_ps2mouse.v
d64c4f3707a6d4b3  rtl/sdram/cpu_cache_new.v
f8ed2e9eb95dbd93  rtl/sdram/dpram_256x32.v
c0b4de9468aa32f8  rtl/sdram/dpram_be_1024x16.v
3049c7e681b0d1ba  rtl/sdram/sdram_ctrl.v
dfefd07f048e5df1  rtl/sdram/tpram_128x32.v
72b06c24a89a5309  rtl/sdram/tpram_be_512x16.v
8e1836a678053df2  rtl/soc/TG68K.vhd
85b86c8fb6ad5988  rtl/soc/minimig_defines.vh
ec1fbaefe3be4e14  rtl/tg68k/README.md
a697cdd468700d99  rtl/tg68k/TG68K_ALU.vhd
b91516d3e0ce5336  rtl/tg68k/TG68K_Pack.vhd
263ab4c574571b08  rtl/tg68k/TG68KdotC_Kernel.vhd
```
