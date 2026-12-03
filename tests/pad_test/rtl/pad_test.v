/* pad_test -- bring-up of the pad board on header U7 (Extra_PCB_Pads_U7) on the QMTECH 10CL025 core board */
/* The PC reads everything over JTAG (In-System Sources and Probes, driver pad.tcl): */
/*   probe : ID, the 12 pad lines as they are now, and per pad the lines read in four phases of the select cycle */
/*   source: bit 0 = drive the two select lines (0 after loading: select is only pulled high by the board's 10k) */
/* With select driven, the select cycle of a Mega Drive 6-button pad runs once per 2^20 clocks (21 ms): */
/*   phase 0 high: Up Down Left Right B C / phase 1 low: Up Down 0 0 A Start / phase 5 low: 0 0 0 0 (6-button) */
/*   phase 6 high: Z Y X Mode on Up Down Left Right */
/* The LED (active low) is on while any line of either pad is low. */

`default_nettype none

module pad_test
(
input  wire       CLOCK_50,
input  wire [5:0] PAD1,
input  wire [5:0] PAD2,
output wire       PAD1_SEL,
output wire       PAD2_SEL,
output wire       LEDR
);

/* the ID the PC checks first ("PAD1" in ASCII) */
localparam [31:0] ID         = 32'h50414431;
/* clocks per phase of the select cycle: 10 us at 50 MHz */
localparam [9:0]  PHASE_CLKS = 10'd500;
/* the phases of one cycle; the cycle counter's width (2^20 clocks = 21 ms) */
localparam [3:0]  PHASES     = 4'd8;
localparam        CYCLE_BITS = 20;
/* the phases whose readings are kept */
localparam [2:0]  PH_HIGH0   = 3'd0;
localparam [2:0]  PH_LOW1    = 3'd1;
localparam [2:0]  PH_LOW5    = 3'd5;
/* the last of the kept phases */
localparam [2:0]  PH_HIGH6   = 3'd6;
/* width of the probe: ID, live lines, two pads x four readings, frame counter, select on */
localparam        PROBE_W    = 32 + 12 + 48 + 8 + 1;
/* all six lines of a pad high (nothing pressed) */
localparam [5:0]  ALL_HIGH   = 6'b111111;

/* the pad lines through two flip-flops (they come from outside) */
reg  [11:0] r_sync1;
reg  [11:0] r_sync2;
/* the readings of the four kept phases, pad 1 and pad 2 */
reg  [5:0]  r_p1_ph0;
reg  [5:0]  r_p1_ph1;
reg  [5:0]  r_p1_ph5;
reg  [5:0]  r_p1_ph6;
reg  [5:0]  r_p2_ph0;
reg  [5:0]  r_p2_ph1;
reg  [5:0]  r_p2_ph5;
reg  [5:0]  r_p2_ph6;
/* cycle counter, phase counter, clocks in the phase */
reg  [CYCLE_BITS-1:0] r_cycle;
reg  [3:0]  r_phase;
reg  [9:0]  r_clks;
/* the select level the FPGA drives; cycles done (the PC sees them count) */
reg         r_sel;
reg  [7:0]  r_frames;
/* the JTAG source: bit 0 = drive select */
wire [0:0]  w_src;
/* the live lines of each pad */
wire [5:0]  w_p1;
wire [5:0]  w_p2;

/* pad 1 is the lower half of the synchronised lines */
assign w_p1 = r_sync2[5:0];
assign w_p2 = r_sync2[11:6];
/* select is driven only when the PC switched it on; otherwise the board's pull-up holds it high */
assign PAD1_SEL = w_src[0] ? r_sel : 1'bz;
assign PAD2_SEL = w_src[0] ? r_sel : 1'bz;
/* LED on (low) while any line is low */
assign LEDR = !((w_p1 != ALL_HIGH) || (w_p2 != ALL_HIGH));

/* the lines come from outside: two flip-flops */
always @(posedge CLOCK_50)
begin
    r_sync1 <= {PAD2, PAD1};
    r_sync2 <= r_sync1;
end

/* the select cycle: start every 2^20 clocks, eight phases of 10 us, high - low alternately */
always @(posedge CLOCK_50)
begin
    r_cycle <= r_cycle + 1'b1;
/* a new cycle starts: phase 0 with select high */
    if (r_cycle == 0)
    begin
        r_phase <= 0;
        r_clks  <= 0;
        r_sel   <= 1'b1;
    end
    else if (r_phase < PHASES)
    begin
        r_clks <= r_clks + 1'b1;
/* end of a phase: keep the reading, go to the next phase with the other select level */
        if (r_clks == PHASE_CLKS - 1'b1)
        begin
            r_clks  <= 0;
            r_phase <= r_phase + 1'b1;
            r_sel   <= !r_sel;
/* the readings this test shows */
            if (r_phase[2:0] == PH_HIGH0)
            begin
                r_p1_ph0 <= w_p1;
                r_p2_ph0 <= w_p2;
            end
/* phase 1: select low */
            if (r_phase[2:0] == PH_LOW1)
            begin
                r_p1_ph1 <= w_p1;
                r_p2_ph1 <= w_p2;
            end
/* phase 5: select low for the third time */
            if (r_phase[2:0] == PH_LOW5)
            begin
                r_p1_ph5 <= w_p1;
                r_p2_ph5 <= w_p2;
            end
/* phase 6: the extra buttons of a 6-button pad */
            if (r_phase[2:0] == PH_HIGH6)
            begin
                r_p1_ph6 <= w_p1;
                r_p2_ph6 <= w_p2;
            end
/* after the last phase select stays high until the next cycle */
            if (r_phase == PHASES - 1'b1)
            begin
                r_sel    <= 1'b1;
                r_frames <= r_frames + 1'b1;
            end
        end
    end
end

/* the PC's window: one probe, one source bit */
altsource_probe #(
    .sld_auto_instance_index ("YES"), .sld_instance_index (0), .instance_id ("PADS"),
    .probe_width (PROBE_W), .source_width (1), .source_initial_value ("0"), .enable_metastability ("NO")
) u_issp (.probe ({ID, r_sync2, r_p1_ph0, r_p1_ph1, r_p1_ph5, r_p1_ph6, r_p2_ph0, r_p2_ph1, r_p2_ph5, r_p2_ph6,
                   r_frames, w_src[0]}), .source (w_src));

endmodule

/* other files keep the default net type */
`default_nettype wire
