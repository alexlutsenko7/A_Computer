# 3D_case: case for the L computer (10CL025 core board on the I/O board revision 2 and the pad board U7)

Two printed halves, glued together (the case is not meant to be opened). Only the I/O board's connectors are reachable.
Outside 89.5 x 163.4 x 25.5 mm (the D-sub shells and the microSD card stand out of the walls). Joystick sockets at both
ends: the I/O board's two DB9 at one end, the pad board's (`Extra_PCB_Pads_U7`) two at the other.

| File | Role |
|---|---|
| `case.py` | The model (CadQuery 2.8, Python): every dimension is a named constant at the top |
| `check_walls.py` | Wall thickness check of the two STL files: nothing may be thinner than `WALL_MIN` (1 mm) |
| `out/L_case_bottom.stl`, `out/L_case_top.stl` | For the printer, in print orientation (the top half lies on its ceiling); no supports needed |
| `out/L_case_bottom.step`, `out/L_case_top.step` | The same halves for a CAD program, in assembled position |
| `out/L_case_assembly.step` | Both halves + I/O board (KiCad model) + core board (blocks) for a look in a CAD program; made by `case.py`, not in the repository (16 MB) |
| `out/*.svg`, `out/*.png` | Line drawings (`closed_pads.svg` = the pad board end) |
| `ref/io_board_r2.step` | I/O board with parts for the fit check (no models: J1, J3, J5, J7, J8, J9); not in the repository: `kicad-cli pcb export step --subst-models -o 3D_case/ref/io_board_r2.step Extra_PCB_CycloneIV_R2/Extra_PCB_CycloneIV_R2.kicad_pcb`. Without it `case.py` checks the core board only |

Build (in this folder): `C:\Tools\cadquery_env\Scripts\python.exe case.py` (prints the sizes and the fit check: common volume
of each half with the three boards, must be 0; the pad board is checked as blocks: board, sockets, underside parts and legs). Then `C:\Tools\cadquery_env\Scripts\python.exe check_walls.py` (about 2 minutes):
it slices both STL files on a 0.1 mm grid and reports every wall, fin or lip thinner than 1 mm (it sees what is thinner than 0.9 mm).

## Design

- **Bottom half**: tray up to the top side of the I/O board. Four posts (7 mm) stand under the I/O board's holes H1-H4, each
  with a **2.8 mm pin through the hole**, 2.5 mm above the board: the pin tops are melted down onto the board (heat
  staking), so the board is fixed to the bottom half and can be tested before the top is glued on. 5 mm under the board for header pins and DB9 legs.
  The pad board has no holes: it hangs on the core board's header U7. Three ribs from the floor stand 0.3 mm under its
  outer edge (1.2 mm wide strip, X ranges clear of the underside parts nearest to the edge: R8, R16, C2).
- **Top half**: no posts (user). One block from the far wall stands 0.5 mm over the pad board between its two sockets.
  The halves are lined up by the five D-sub sockets: their flanges and jack screws stand in the openings of both end walls
  and the VGA wall (0.3 mm from the walls, 0.3 mm play at the sides). The side walls carry nothing: the core board is as
  wide as the case inside and the top half has to pass it.
- **Joint** = top side of the I/O board: all sockets sit on that side, so the top half drops over them.
- **Openings**: 4 x DB9 (two at each end) and VGA (flange, shell and jack screws), 2 x USB-A, USB-C (the whole plug goes in), microSD (wide
  enough to pinch the card), audio jack. Around them the wall is thinned from outside to 1 mm so plugs seat fully.
  The D-sub openings are open up to the ceiling. **No wall is thinner than 1 mm.**
- The core board's DC jack is in line with the board edge and is not used: it sits behind a closed wall.

## Taken from measurements / to check on the real boards before printing

| Constant | Value | Source |
|---|---|---|
| `CORE_GAP` | 3.0 mm | user's measurement: gap between the two boards; boards alone 84 x 145 mm (the model: 84.3 x 144.5) |
| pad board level | = the I/O board's | the model assumes the same 3 mm under the core board on the U7 side (hand soldered: measure; `PAD_RIB_GAP` 0.3 mm and `PAD_HOLD_GAP` 0.5 mm take small differences) |
| pad board sockets | X 18.18 / 66.28, flange 0.40 mm over the edge | from the KiCad board file (same socket as the I/O board's, heights from its STEP model) |
| `JACK_H` | 9.5 mm | user's measurement: DC jack above the core board |
| `JACK_OVERHANG` | 0 | user: the DC jack is in line with the board edge |
| `STANDOFF` | 5.0 mm | longest pin under the I/O board must be shorter |
| core board position | X 0.18..84.28 | from the QMTECH drawing (header rows 1.8 mm from the edges), 0.6 mm to the walls |
| USB-C, microSD, audio jack, USB-A heights | datasheets | these parts have no 3D model in the fit check |

Printing: 0.2 mm layers, 3 perimeters; PETG or PLA. First print: check the fit of the board on the pins and of the plugs
before gluing.
