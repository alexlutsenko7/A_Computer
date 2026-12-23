L - installing the machines

The board's flash holds the machine menu and three machines at a time. You choose which three.

1. Format a microSD card as FAT32 or FAT16 (not exFAT).
2. Copy the folder MACHINES to the root folder of the card. It holds one file per machine and core board:
   ..._10cl025.LMC for the Cyclone 10 LP 10CL025 board, ..._ep4ce15.LMC for the Cyclone IV EP4CE15 board.
   The menu lists only the files made for its own board.
   The EP4CE15 board (with I/O board revision 1 and ESP32 firmware v1) is no longer supported: its files here
   are the last ones made for it and are not updated any more.
3. Put the card into the board and switch it on. In the machine menu press F12, choose a machine and then
   the position (1 to 3) it goes into. Wait for "Installed." (about 15 seconds). Repeat for the other positions.

Machines: LSpectrum (ZX Spectrum 128K), L64 (Commodore 64), LTari 800 / LTari 130 (Atari 800XL / 130XE),
LNES (Nintendo Entertainment System), LMega (Sega Mega Drive / Genesis; 10CL025 board only),
LNext (ZX Spectrum Next; 10CL025 board only), LDoom (id Software's Doom; 10CL025 board only),
LQuake (id Software's Quake II; 10CL025 board only), LDuke (Duke Nukem 3D; 10CL025 board only),
LAmiga (Amiga 1200; 10CL025 board only).
LNext needs the Spectrum Next distribution (https://www.specnext.com/latestdistro/) copied into a folder ZXNEXT
in the root folder of a FAT32 card. All machines for the 10CL025 board have been tested on the board.

ESP32_UPDATE/<v1 or v2>/LESP32.BIN updates the ESP32's firmware (v1 = I/O board revision 1, v2 = revision 2):
copy the file of your I/O board to the root folder of the card and switch the board on. LNES, LMega, LNext, LDoom,
LQuake, LDuke and LAmiga need this firmware; do this before installing them.

MENU_UPDATE/<board>/LUPDATE.BIN updates the machine menu itself: copy the file of YOUR board to the root
folder of the card and switch the board on. A menu file for the other board leaves the board unable to start
(a USB-Blaster is then needed), so take care. It is only needed when a new version of the menu is published.

Step by step and in your language: <language>/L_Installation_Guide_<language>.pdf.
Keys, menus, joysticks: <language>/L_User_Manual_<language>.pdf.
Languages: EN English, SP Espanol, PT Portugues, DE Deutsch, FR Francais, UA Ukrainska, RU Russkiy, CN Zhongwen,
KR Hangugeo, JP Nihongo.

LDoom needs a Doom WAD file anywhere on the card (DOOM1.WAD of the shareware Doom, or your own DOOM.WAD /
DOOM2.WAD ...). LQuake needs the folder QUAKE2/baseq2 with pak0.pak (the Quake II demo's, or your own full game's
pak0.pak, pak1.pak, pak2.pak) and the empty folders QUAKE2/baseq2/save/current, save/save0 ... save/save14 and
QUAKE2/baseq2/scrnshot. LDuke needs the folder DUKE3D with DUKE3D.GRP (the shareware Duke Nukem 3D's, or
your own full game's). All three need the ESP32 firmware v2.
The game data files are not part of L: you get them yourself. Only the shareware / demo files (DOOM1.WAD, the
Quake II demo's pak0.pak, the shareware DUKE3D.GRP) may be passed on; the full games' files must be your own,
bought copies (for example from GOG or Steam).

LAmiga needs an Amiga Kickstart ROM, which is copyrighted and must be bought: from Hyperion Entertainment
(AmigaOS 3.2 or 3.1.4, which come with the Kickstart for the A1200) or with Cloanto's Amiga Forever, or read
from an Amiga you own. Put it on the card as AMIGA/KICK.ROM (an Amiga Forever ROM needs its rom.key beside it).
AmigaOS (Workbench) is bought too. Floppy images (.adf) and hard disk images (.hdf) go into the folder AMIGA.
The free AROS ROM also starts the machine. LAmiga needs the ESP32 firmware v2.

Not included: games and other programs, the Doom, Quake II and Duke Nukem 3D game data, the Amiga Kickstart ROM
and AmigaOS, the Commodore 64 ROMs (copyrighted) and the Spectrum Next's system files.
Get them yourself; see section 5 of the installation guide.
