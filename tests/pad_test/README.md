# pad_test -- bring-up of the pad board on header U7 (Extra_PCB_Pads_U7), QMTECH 10CL025

A JTAG-only image (never in the flash) that reads both pad sockets and shows them on the PC over In-System Sources and Probes.
Used on 2026-12-02: header row order right, all 12 lines, both of the user's pads read as 6-button pads.

```
cd tests/pad_test
quartus_sh --flow compile pad_test
quartus_pgm -c USB-Blaster -m JTAG -o "p;output_files/pad_test.sof"
quartus_stp -t pad.tcl show          # one reading
quartus_stp -t pad.tcl sel 1         # drive the select lines (6-button cycle every 21 ms); sel 0 = not driven
quartus_stp -t pad.tcl watch 120     # print every change for 120 s
```

Start with `sel 0` on a new board: the select pins stay undriven (pulled high by the board's 10k), so a wrong
row order cannot make the FPGA drive against a buffer output. The LED shows the lines in the resting state only
(Up Down Left Right B C); A, Start, X, Y, Z appear only in the select cycle (the PC sees them).

`sim/run_sim.sh`: the machines' pad reader `LNES/ep4_ce15/rtl/md_pads.v` and `LSpectrum/ep4_ce15/rtl/osd_joy.v`
against pad models (Questa FSE).
