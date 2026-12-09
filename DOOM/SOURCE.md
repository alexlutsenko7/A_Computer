# DOOM: source and version

id Software's Doom source code (the Linux version 1.10 of 1997), the game engine of LDoom (`LDoom/10cl025`).

- Origin: https://github.com/id-Software/DOOM, commit `a77dfb96cb91780ca334d0d4cfd86957558007e0`
  (`linuxdoom-1.10/`, `LICENSE.TXT`, `README.TXT`; `ipx/`, `sersrc/`, `sndserv/` and the CVS folder not taken).
- Licence: GNU GPL version 2 (`LICENSE.TXT`). Copyright id Software.
- Copied unchanged on 2026-12-07. Do not edit these files. LDoom compiles all of them except the
  system-specific ones (`i_main.c`, `i_system.c`, `i_video.c`, `i_sound.c`, `i_net.c`) and `m_fixed.c`,
  which LDoom's own files in `LDoom/10cl025/sw/port/` replace.
- Only the engine: the game data (the WAD file: DOOM1.WAD, DOOM.WAD, DOOM2.WAD, ...) is not part of it.
  The user puts their own WAD file on the SD card; the shareware DOOM1.WAD may be shared unchanged.

## SHA-256 (first 16 hex digits)
```
32b1062f7da84967  LICENSE.TXT
360d81775941de3c  README.TXT
39d36f17eaa720d8  linuxdoom-1.10/ChangeLog
d1550479ede23e6a  linuxdoom-1.10/FILES
b01313ac5e7f02f1  linuxdoom-1.10/FILES2
d7c8b84941f86fcc  linuxdoom-1.10/Makefile
ad8cb37ce39ebe08  linuxdoom-1.10/README.asm
f2e4c3a41755e471  linuxdoom-1.10/README.b
7ab90d3c545b5b39  linuxdoom-1.10/README.book
c33c16a2f3e20044  linuxdoom-1.10/README.gl
51dcbc8f885e2b8d  linuxdoom-1.10/README.sound
24639c0335ae27b9  linuxdoom-1.10/TODO
a439be31195ac733  linuxdoom-1.10/am_map.c
75c3671cbc7f003e  linuxdoom-1.10/am_map.h
b018968e3aef65e0  linuxdoom-1.10/d_englsh.h
24ba8629e157f4f7  linuxdoom-1.10/d_event.h
018e635134bb064b  linuxdoom-1.10/d_french.h
76531d5366de1157  linuxdoom-1.10/d_items.c
322a73acb345703c  linuxdoom-1.10/d_items.h
a100743fc5e53273  linuxdoom-1.10/d_main.c
adb0988d417528bd  linuxdoom-1.10/d_main.h
8f28965cb410bc91  linuxdoom-1.10/d_net.c
54d77e10fe98e7ad  linuxdoom-1.10/d_net.h
9c9a342ab7c3661a  linuxdoom-1.10/d_player.h
fac8baf1195a1a1a  linuxdoom-1.10/d_textur.h
a8d3d4943495c729  linuxdoom-1.10/d_think.h
2f70caa7c1873658  linuxdoom-1.10/d_ticcmd.h
f0504fd3926491ee  linuxdoom-1.10/doomdata.h
ec38f30185ae4cd7  linuxdoom-1.10/doomdef.c
643daca966fb762f  linuxdoom-1.10/doomdef.h
12d068a8e82d2fa0  linuxdoom-1.10/doomstat.c
c8b9eb311ec529a3  linuxdoom-1.10/doomstat.h
e2b8da9ed44c6686  linuxdoom-1.10/doomtype.h
41cff21632b61f06  linuxdoom-1.10/dstrings.c
de1d24709df885ac  linuxdoom-1.10/dstrings.h
c443ab18b6fa27df  linuxdoom-1.10/f_finale.c
ee5cb17f104a894d  linuxdoom-1.10/f_finale.h
eafbc10e5a56ded3  linuxdoom-1.10/f_wipe.c
fff2fb466d978eb4  linuxdoom-1.10/f_wipe.h
bc8e2e0d76a70f81  linuxdoom-1.10/g_game.c
ab47e29d7506cda9  linuxdoom-1.10/g_game.h
2e0f06d46e0c581b  linuxdoom-1.10/hu_lib.c
611143caa98ef139  linuxdoom-1.10/hu_lib.h
0273745e404b2d15  linuxdoom-1.10/hu_stuff.c
09a1c0ef0434b0b4  linuxdoom-1.10/hu_stuff.h
1d6b65a4f4857a28  linuxdoom-1.10/i_main.c
bc7637299d67665e  linuxdoom-1.10/i_net.c
0c32e01a687cda4e  linuxdoom-1.10/i_net.h
8a11322daa57ba40  linuxdoom-1.10/i_sound.c
7a4171979ac20b40  linuxdoom-1.10/i_sound.h
19bd049d4c421a88  linuxdoom-1.10/i_system.c
426ccb2f2b29faca  linuxdoom-1.10/i_system.h
6d5c85ca7e5e97ee  linuxdoom-1.10/i_video.c
d9af47ac4d55f1ac  linuxdoom-1.10/i_video.h
e09631527669ee52  linuxdoom-1.10/info.c
3e68ee6cc13323e6  linuxdoom-1.10/info.h
f303d6d574b8d3ae  linuxdoom-1.10/m_argv.c
388205a8bda230f4  linuxdoom-1.10/m_argv.h
98f3aea4f43d4d75  linuxdoom-1.10/m_bbox.c
fc041f774ff1f7b2  linuxdoom-1.10/m_bbox.h
e4baaf3be54d0c06  linuxdoom-1.10/m_cheat.c
92f43c6df575a07b  linuxdoom-1.10/m_cheat.h
a4472841bc8890c5  linuxdoom-1.10/m_fixed.c
67aa3925a905d448  linuxdoom-1.10/m_fixed.h
62d58889f7dcbdef  linuxdoom-1.10/m_menu.c
ccfc1f2abe50cbb7  linuxdoom-1.10/m_menu.h
97f8771f7ad72e0f  linuxdoom-1.10/m_misc.c
5cf237e545bd93d0  linuxdoom-1.10/m_misc.h
8d89f5cfcbbd0170  linuxdoom-1.10/m_random.c
31ec17387c9b7148  linuxdoom-1.10/m_random.h
3622bd59399d7c0b  linuxdoom-1.10/m_swap.c
04e76b9143f1d78a  linuxdoom-1.10/m_swap.h
0b4de846cef16d92  linuxdoom-1.10/p_ceilng.c
2e44a6051f272069  linuxdoom-1.10/p_doors.c
bfe1e3c039443d78  linuxdoom-1.10/p_enemy.c
c22ad7b7112d28c8  linuxdoom-1.10/p_floor.c
72e9bbabe560ef54  linuxdoom-1.10/p_inter.c
348edaf0dbbac0b4  linuxdoom-1.10/p_inter.h
0ade56b8514b3e11  linuxdoom-1.10/p_lights.c
8d71f591ed5f2658  linuxdoom-1.10/p_local.h
752c7873c81fe6b1  linuxdoom-1.10/p_map.c
4d93e06d11160fb9  linuxdoom-1.10/p_maputl.c
21a39bdbd746d6fb  linuxdoom-1.10/p_mobj.c
85be6ea83fc4b5f9  linuxdoom-1.10/p_mobj.h
15f27dd1282ef973  linuxdoom-1.10/p_plats.c
b47100f9c2c2c4f7  linuxdoom-1.10/p_pspr.c
21b95a0eb8b90128  linuxdoom-1.10/p_pspr.h
e961f04355d44a8e  linuxdoom-1.10/p_saveg.c
31457a112b24c4bd  linuxdoom-1.10/p_saveg.h
cc56c3ef5eb73aae  linuxdoom-1.10/p_setup.c
ffffe92a94edde83  linuxdoom-1.10/p_setup.h
81014a71e4155db6  linuxdoom-1.10/p_sight.c
1eed828498af033b  linuxdoom-1.10/p_spec.c
95d93e2e3b803126  linuxdoom-1.10/p_spec.h
ac7effb3c4cfce1e  linuxdoom-1.10/p_switch.c
b717afb76c138954  linuxdoom-1.10/p_telept.c
21a638b7b1ae4fcb  linuxdoom-1.10/p_tick.c
a0512fd19e760d5d  linuxdoom-1.10/p_tick.h
ecb5bab44ab9326c  linuxdoom-1.10/p_user.c
26f3459ca881d09f  linuxdoom-1.10/r_bsp.c
08ca429757b65ac3  linuxdoom-1.10/r_bsp.h
0d0e83faec506d6b  linuxdoom-1.10/r_data.c
4dbb1515b2e1be1e  linuxdoom-1.10/r_data.h
d8856503bea02282  linuxdoom-1.10/r_defs.h
b19edd950d3d56d2  linuxdoom-1.10/r_draw.c
4ab1c0bbf7dba371  linuxdoom-1.10/r_draw.h
b92f15cbc8620b38  linuxdoom-1.10/r_local.h
2aae43cf807929a8  linuxdoom-1.10/r_main.c
9576bf120653af71  linuxdoom-1.10/r_main.h
e20397d9218bec00  linuxdoom-1.10/r_plane.c
abc99d0fc7845c8e  linuxdoom-1.10/r_plane.h
cf89e394506dceb6  linuxdoom-1.10/r_segs.c
9343a51c57d93f13  linuxdoom-1.10/r_segs.h
6bfc7d79c51943af  linuxdoom-1.10/r_sky.c
2c4a650afa36997c  linuxdoom-1.10/r_sky.h
35a0d8f2e6a8f88f  linuxdoom-1.10/r_state.h
b3ff03ba213782ed  linuxdoom-1.10/r_things.c
7e7a985f29f971e7  linuxdoom-1.10/r_things.h
4feb68dcba872629  linuxdoom-1.10/s_sound.c
d747126bc8105ef5  linuxdoom-1.10/s_sound.h
d489534e93fdb20c  linuxdoom-1.10/sounds.c
fa5a6c19c689eeb6  linuxdoom-1.10/sounds.h
da10b839e317054a  linuxdoom-1.10/st_lib.c
8ae86cf219785672  linuxdoom-1.10/st_lib.h
aaff5a9391d93d4d  linuxdoom-1.10/st_stuff.c
0e2aad8828e13314  linuxdoom-1.10/st_stuff.h
db8759f4311654c6  linuxdoom-1.10/tables.c
54e366ed33a0bd65  linuxdoom-1.10/tables.h
52fb89efb1e6de38  linuxdoom-1.10/v_video.c
728500c3b693d1ba  linuxdoom-1.10/v_video.h
a193860a2a1f671a  linuxdoom-1.10/w_wad.c
1c5f7a0f6ba41f1f  linuxdoom-1.10/w_wad.h
d894ead3416d3d21  linuxdoom-1.10/wi_stuff.c
57ab19c222d6e541  linuxdoom-1.10/wi_stuff.h
80174204a0a2c96e  linuxdoom-1.10/z_zone.c
46498575b14b5f55  linuxdoom-1.10/z_zone.h
```
