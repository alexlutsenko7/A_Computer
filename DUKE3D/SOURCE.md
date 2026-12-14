# DUKE3D: source and version

Chocolate Duke Nukem 3D (Fabien Sanglard and contributors), a portable C version of the Duke Nukem 3D source code
3D Realms released in 2003, with Ken Silverman's Build engine. The game engine of LDuke (`LDuke/10cl025`).

- Origin: https://github.com/fabiensanglard/chocolate_duke3D, commit `1cfa1909aa1f5a5ab159301044ca499673bc2283`
  (2019-03-08): `Engine/src/` (without `enet/` and `windows/`), `Game/src/`, `README.md`. The IDE projects (Visual
  Studio, Xcode), the autoconf files and the `Makefile.am` files were not taken.
- Licences:
  - the game (`Game/src/`, 3D Realms' code; Apogee's sound library `Game/src/audiolib/`): GNU GPL version 2 or later
    (`COPYING.TXT`, the GPL-2 text; the files' own headers);
  - the Build engine (`Engine/src/`): Ken Silverman's Build licence (`BUILDLIC.TXT`, from
    https://github.com/jonof/jfbuild `buildlic.txt`, the same text Ken Silverman published): changes and
    distribution allowed, only free of charge and through the internet, no commercial use, the licence text and
    the copyright lines kept;
  - `Engine/src/unix_compat.h`: GPL-3 or later (its header).
- Copied unchanged on 2026-12-11. Do not edit these files. LDuke compiles the files it needs from here, four of
  them as changed copies in `LDuke/10cl025/sw/patched/` (`midi.c`, `filesystem.c`, `mv_mix.c`, `mvreverb.c`; each
  change marked "LDuke"), and replaces the SDL platform layer (`display.c`, `dsl.c`, `sdl_midi.c`, the network
  code) with its own files in `LDuke/10cl025/sw/port/`.
- Only the engine: the game data (`DUKE3D.GRP`: the shareware 1.3, the full 1.3D or the Atomic Edition 1.4 / 1.5)
  is not part of it. The user puts their own GRP file on the SD card; the shareware GRP may be shared unchanged.

## SHA-256 (first 16 hex digits)
```
54856ef1e01f294f  BUILDLIC.TXT
32b1062f7da84967  COPYING.TXT
0209f1dfa4a368da  Engine/src/build.h
f55c14217af4d540  Engine/src/cache.c
282f13bb9ce7ce8f  Engine/src/cache.h
07d4a3a7c7b017f2  Engine/src/display.c
9e4c7519637c2499  Engine/src/display.h
914a8b30ebc65210  Engine/src/draw.c
efdc7f537663edf9  Engine/src/draw.h
caf3e3f02a550d3f  Engine/src/dummy_multi.c
96b8d49494ee1c40  Engine/src/engine.c
272ed626dc3b38ef  Engine/src/engine.h
a68ac2903d524344  Engine/src/filesystem.c
7970d31a58426805  Engine/src/filesystem.h
f718e1a1e194f3dc  Engine/src/fixedPoint_math.c
8d8a9c3abc72cd24  Engine/src/fixedPoint_math.h
82f770509f21d6f5  Engine/src/icon.h
ab46cf98c4111bef  Engine/src/macos_compat.h
2d37d8b2e101d6f2  Engine/src/mmulti.c
389f610819bb79f8  Engine/src/mmulti.cpp
0a919f793413b442  Engine/src/mmulti_stable.cpp
be596da35495efc9  Engine/src/mmulti_stable.h
879f4a0ceef512d4  Engine/src/mmulti_unstable.h
9513926e382c519d  Engine/src/multi.c
d2539148372e9be9  Engine/src/network.c
8c2eeecb72290ad9  Engine/src/network.h
169805ca56641055  Engine/src/platform.h
ace255db2242a368  Engine/src/tiles.c
4ae1b659bfe40323  Engine/src/tiles.h
6dbbb09bbe8e9138  Engine/src/unix_compat.h
3ead8fbce93f5f0d  Engine/src/win32_compat.h
6400a301d13eb8e2  Game/src/DbgHelp.h
cf9490d329e5df59  Game/src/_functio.h
d93a428230bca1da  Game/src/_rts.h
c4ba131c0d63d611  Game/src/actors.c
4fbf354feac003a9  Game/src/animlib.c
2b2656dcd3717c50  Game/src/animlib.h
89016a1bafdc34b3  Game/src/audiolib/_al_midi.h
da4ca5579f132904  Game/src/audiolib/_blaster.h
e5794aca8b001855  Game/src/audiolib/_guswave.h
73ce71a48358f8da  Game/src/audiolib/_midi.h
0bf14728a77f7d2b  Game/src/audiolib/_multivc.h
4b69d071ba6a461f  Game/src/audiolib/_pas16.h
45d2e2ef07f3316c  Game/src/audiolib/_sndscap.h
0183094d4f6a1577  Game/src/audiolib/adlibfx.c
91a64ebcc2a29ae9  Game/src/audiolib/adlibfx.h
9c2e42f1f5fcc23e  Game/src/audiolib/al_midi.c
c55422be234e18be  Game/src/audiolib/al_midi.h
259fa58fc03e764e  Game/src/audiolib/assert.h
a22634e03ff41171  Game/src/audiolib/awe32.c
b574ff66ac08c02f  Game/src/audiolib/awe32.h
902c9212e6a5f7cf  Game/src/audiolib/blaster.c
437a9b60ad3ba7ae  Game/src/audiolib/blaster.h
240e310d72f0c70d  Game/src/audiolib/ctaweapi.h
111e7f4c7a6562b8  Game/src/audiolib/debugio.c
425012430ddfdce1  Game/src/audiolib/debugio.h
9c6a4832bf753d03  Game/src/audiolib/dma.c
c34409d4034d8b22  Game/src/audiolib/dma.h
f04d4d3577c066d4  Game/src/audiolib/dpmi.c
1aa360699107d7e8  Game/src/audiolib/dpmi.h
afe586d58bcf0ad1  Game/src/audiolib/dsl.c
e8fb8e234560cbde  Game/src/audiolib/dsl.h
0d249c36e292115a  Game/src/audiolib/fx_man.c
dc278f539d50f281  Game/src/audiolib/fx_man.h
01750bc5a50c246b  Game/src/audiolib/gmtimbre.c
1dcb99c72efafa49  Game/src/audiolib/gus.c
b488b5a45528530a  Game/src/audiolib/gusmidi.c
d20cb8dea9ea9e35  Game/src/audiolib/gusmidi.h
fc9f86b32fdcf907  Game/src/audiolib/guswave.c
5d829dcd0bb29a4c  Game/src/audiolib/guswave.h
335501a944a614ea  Game/src/audiolib/interrup.h
44b43beb5d78a68c  Game/src/audiolib/irq.c
53a5b92e92c1ad3b  Game/src/audiolib/irq.h
69a2c14f94ffee8d  Game/src/audiolib/leetimbr.c
0569bb3d93e5162c  Game/src/audiolib/linklist.h
c8b71f57fbe5f8e6  Game/src/audiolib/ll_man.c
11842cdcc514a073  Game/src/audiolib/ll_man.h
a23689139f484905  Game/src/audiolib/memcheck.h
6e5b11319b1ce926  Game/src/audiolib/midi.c
1b1c8c61ef76cd5c  Game/src/audiolib/midi.h
ffa23d1853764ed2  Game/src/audiolib/mpu401.c
bec501d433625f28  Game/src/audiolib/mpu401.h
18e9327ffcac66ee  Game/src/audiolib/multivoc.c
b53d4a6a3af8b154  Game/src/audiolib/multivoc.h
8d1fd6a6834f1351  Game/src/audiolib/music.c
7b6b8c481da97e4a  Game/src/audiolib/music.h
3662eb202795942c  Game/src/audiolib/mv_mix.asm
50d911868a329d6f  Game/src/audiolib/mv_mix.c
b1e81c5088442045  Game/src/audiolib/mv_mix16.asm
bfaba251b8293fc3  Game/src/audiolib/mvreverb.asm
c4ff5c3956a65aa8  Game/src/audiolib/mvreverb.c
0c614a76842a259f  Game/src/audiolib/myprint.c
d1cb684a5d0b5b97  Game/src/audiolib/myprint.h
bacc2ba493da5a05  Game/src/audiolib/newgf1.h
29c8c9e802c1cb4c  Game/src/audiolib/nodpmi.c
1802b1967f1387b1  Game/src/audiolib/nomusic.c
e0bad6f9b42a4cd0  Game/src/audiolib/pas16.c
bcdfd2bd773163e2  Game/src/audiolib/pas16.h
f0add59691ca4f06  Game/src/audiolib/pitch.c
d8e6564aef809a85  Game/src/audiolib/pitch.h
c81dca957bf004af  Game/src/audiolib/sndcards.h
e944524dbf77e8ea  Game/src/audiolib/sndscape.c
3821e8c77e379dee  Game/src/audiolib/sndscape.h
e256f3dc9125aba0  Game/src/audiolib/sndsrc.c
9c796f33a74d87c7  Game/src/audiolib/sndsrc.h
9523c47bf1ab4ec0  Game/src/audiolib/standard.h
3b36776c7877f177  Game/src/audiolib/task_man.c
ecdedecf15943e0a  Game/src/audiolib/task_man.h
f1671c2974784538  Game/src/audiolib/user.c
f827b2fe4d03c588  Game/src/audiolib/user.h
5fb5d37ab0468252  Game/src/audiolib/usrhooks.c
3c6a4cf2f73d56e1  Game/src/audiolib/usrhooks.h
1e90159f6721a9bc  Game/src/audiolib/util.h
e84caa2857ea6fd9  Game/src/config.c
3215ce16114bf228  Game/src/config.h
11017e6ee483e20a  Game/src/console.c
299a1ff53f0cb7ab  Game/src/console.h
cb725e0347ebfcf6  Game/src/control.c
1840210000229a2f  Game/src/control.h
5eb23a6389c56e66  Game/src/cvar_defs.c
f553ee56daa746fa  Game/src/cvar_defs.h
e44500a371ec6471  Game/src/cvars.c
bacb9e1633f75c98  Game/src/cvars.h
2ec199bb3cc79afc  Game/src/develop.h
770f5a53d9e6b1ef  Game/src/duke3d.h
ed1bf202fcddb30c  Game/src/dukeunix.h
0aad363a105664f7  Game/src/dukewin.h
a4669eb271d575d5  Game/src/dummy_audiolib.c
43c0543c0a90812c  Game/src/file_lib.h
b3beb3c60fb0d705  Game/src/funct.h
e539bd9c91d37985  Game/src/function.h
28a4e1b2a661db5b  Game/src/game.c
70d5b925b3938565  Game/src/game.h
8dc45b707a1926de  Game/src/gamedef.c
92dcf4f681ade51c  Game/src/gamedefs.h
20bf4102e2f19f6a  Game/src/global.c
69efe46900e553c4  Game/src/global.h
30636849772f301f  Game/src/joystick.h
82a177addf6d61d5  Game/src/keyboard.c
6425fcf1177514dd  Game/src/keyboard.h
0b37b6d1e845d80c  Game/src/menues.c
36b08cfe19e0ca90  Game/src/midi/sdl_midi.c
d5e6ae07fe056be2  Game/src/mouse.h
a0dd66580c7f23eb  Game/src/names.h
8ca38e955baa13d7  Game/src/player.c
02fff5b5f34f08c2  Game/src/premap.c
12ef2dcaad4b4c1c  Game/src/premap.h
ef0f2bf14ac2b7a3  Game/src/rts.c
cb22be5275326e89  Game/src/rts.h
b41bfc720cfeb53e  Game/src/scriplib.c
4ab56c006e73f6dd  Game/src/scriplib.h
8f56440772c12c10  Game/src/sector.c
90717752a49a2543  Game/src/sounddebugdefs.h
6b02b9dbf75bc92f  Game/src/soundefs.h
c79e9a57dac34b10  Game/src/sounds.c
fed5bd9efbf90f1a  Game/src/sounds.h
ca25297291b0b91b  Game/src/types.h
a547b945620c716b  Game/src/util_lib.h
4b04349135005d63  README.md
```
