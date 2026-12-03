/* md_pads -- reads the two pads of the pad board on header U7 (Extra_PCB_Pads_U7), 10CL025 only */
/* Used by LNES and LMega. Every 5 ms it runs the select cycle of a Sega Mega Drive 6-button pad */
/* (eight phases of 10 us, select high - low alternately) and keeps four of the readings: */
/*   phase 0, select high: Up Down Left Right B C */
/*   phase 1, select low : Up Down 0 0 A Start   (Left + Right low = a Mega Drive pad) */
/*   phase 5, select low : 0 0 0 0 A Start       (the four low = a 6-button pad) */
/*   phase 6, select high: Z Y X Mode */
/* Anything else in the socket (Atari-style joystick, Master System pad, nothing): directions, */
/* pin 6 as B and pin 9 as C, md = 0. */
/* Outputs are active high, all updated at the end of a cycle: */
/*   btn = {Mode, X, Y, Z, Start, C, B, A, Up, Down, Left, Right} (the low byte is LMega's pad order) */
/* Pad lines: bit 0 Up, 1 Down, 2 Left, 3 Right, 4 B (DB9 pin 6), 5 C (DB9 pin 9), active low. */

`default_nettype none

module md_pads #(
    parameter integer CLK_HZ = 50000000
)
(
input  wire        clk,
input  wire        rst_n,
input  wire [5:0]  pad1_n,
input  wire [5:0]  pad2_n,
output reg         sel1,
output reg         sel2,
output reg  [11:0] btn1,
output reg  [11:0] btn2,
output reg         md1,
output reg         md2,
output reg         six1,
output reg         six2
);

/* clocks per phase (10 us) and per cycle (5 ms) */
localparam integer PHASE_CLKS = CLK_HZ / 100000;
localparam integer CYCLE_CLKS = CLK_HZ / 200;
/* the phases of one cycle */
localparam [3:0]   PHASES     = 4'd8;
/* the phases whose readings are kept */
localparam [3:0]   PH_HIGH0   = 4'd0;
localparam [3:0]   PH_LOW1    = 4'd1;
localparam [3:0]   PH_LOW5    = 4'd5;
/* the extra buttons of a 6-button pad */
localparam [3:0]   PH_HIGH6   = 4'd6;
/* the bits of a reading: Left and Right, the four directions */
localparam integer B_LEFT     = 2;
localparam integer B_RIGHT    = 3;
/* B and C (A and Start with select low) */
localparam integer B_B        = 4;
localparam integer B_C        = 5;
/* nothing pressed in a 6-bit reading; no button in an output */
localparam [5:0]   ALL_HIGH   = 6'b111111;
localparam [11:0]  NO_BTN     = 12'd0;

/* the pad lines through two flip-flops */
reg  [11:0] r_s1;
reg  [11:0] r_s2;
/* the kept readings, pad 1 */
reg  [5:0]  r_a0;
reg  [5:0]  r_a1;
reg  [5:0]  r_a5;
reg  [5:0]  r_a6;
/* the kept readings, pad 2 */
reg  [5:0]  r_b0;
reg  [5:0]  r_b1;
reg  [5:0]  r_b5;
reg  [5:0]  r_b6;
/* clocks in the cycle and in the phase, the phase */
reg  [31:0] r_cyc;
reg  [31:0] r_clk;
reg  [3:0]  r_ph;
/* the readings are complete: decode them */
reg         r_done;

/* a reading decoded: is it a Mega Drive pad, a 6-button one, and its buttons */
function [13:0] decode(input [5:0] ph0, input [5:0] ph1, input [5:0] ph5, input [5:0] ph6);
    reg       b_md;
    reg       b_six;
    reg [3:0] ui4_ext;
    begin
        b_md    = 1'b0;
        b_six   = 1'b0;
        ui4_ext = 4'd0;
/* a Mega Drive pad holds Left and Right low while select is low */
        b_md    = !ph1[B_LEFT] && !ph1[B_RIGHT];
        b_six   = b_md && (ph5[3:0] == 4'd0);
/* phase 6 of a 6-button pad: bit 0 Z, 1 Y, 2 X, 3 Mode */
        if (b_six)
        begin
            ui4_ext = ~ph6[3:0];
        end
/* {md, six, Mode X Y Z, Start C B A, Up Down Left Right}; A and Start exist only on a Mega Drive pad */
        decode = {b_md, b_six, ui4_ext[3], ui4_ext[2], ui4_ext[1], ui4_ext[0],
                  b_md & !ph1[B_C], !ph0[B_C], !ph0[B_B], b_md & !ph1[B_B],
                  !ph0[0], !ph0[1], !ph0[2], !ph0[3]};
    end
endfunction

/* the decoded readings of both pads */
wire [13:0] w_d1;
wire [13:0] w_d2;
assign w_d1 = decode(r_a0, r_a1, r_a5, r_a6);
assign w_d2 = decode(r_b0, r_b1, r_b5, r_b6);

/* the lines come from outside: two flip-flops */
always @(posedge clk)
begin
    r_s1 <= {pad2_n, pad1_n};
    r_s2 <= r_s1;
end

/* the select cycle and the readings */
always @(posedge clk)
begin
    if (!rst_n)
    begin
        r_cyc  <= 0;
        r_clk  <= 0;
        r_ph   <= PHASES;
        r_done <= 1'b0;
        sel1   <= 1'b1;
        sel2   <= 1'b1;
/* nothing read yet: all lines high */
        r_a0   <= ALL_HIGH;
        r_a1   <= ALL_HIGH;
        r_a5   <= ALL_HIGH;
        r_a6   <= ALL_HIGH;
/* pad 2 */
        r_b0   <= ALL_HIGH;
        r_b1   <= ALL_HIGH;
        r_b5   <= ALL_HIGH;
        r_b6   <= ALL_HIGH;
    end
    else
    begin
        r_done <= 1'b0;
/* a new cycle every 5 ms: phase 0 with select high */
        if (r_cyc == CYCLE_CLKS - 1)
        begin
            r_cyc <= 0;
            r_clk <= 0;
            r_ph  <= 0;
            sel1  <= 1'b1;
            sel2  <= 1'b1;
        end
        else
        begin
            r_cyc <= r_cyc + 1;
        end
/* inside the cycle: the end of a phase keeps the reading and turns select over */
        if ((r_ph < PHASES) && (r_cyc != CYCLE_CLKS - 1))
        begin
            if (r_clk == PHASE_CLKS - 1)
            begin
                r_clk <= 0;
                r_ph  <= r_ph + 1'b1;
                sel1  <= !sel1;
                sel2  <= !sel2;
/* phase 0 */
                if (r_ph == PH_HIGH0)
                begin
                    r_a0 <= r_s2[5:0];
                    r_b0 <= r_s2[11:6];
                end
/* phase 1 */
                if (r_ph == PH_LOW1)
                begin
                    r_a1 <= r_s2[5:0];
                    r_b1 <= r_s2[11:6];
                end
/* phase 5 */
                if (r_ph == PH_LOW5)
                begin
                    r_a5 <= r_s2[5:0];
                    r_b5 <= r_s2[11:6];
                end
/* phase 6 */
                if (r_ph == PH_HIGH6)
                begin
                    r_a6 <= r_s2[5:0];
                    r_b6 <= r_s2[11:6];
                end
/* the last phase: select stays high until the next cycle; decode next clock */
                if (r_ph == PHASES - 1'b1)
                begin
                    sel1   <= 1'b1;
                    sel2   <= 1'b1;
                    r_done <= 1'b1;
                end
            end
            else
            begin
                r_clk <= r_clk + 1;
            end
        end
    end
end

/* the outputs change once per cycle */
always @(posedge clk)
begin
    if (!rst_n)
    begin
        btn1 <= NO_BTN;
        btn2 <= NO_BTN;
        md1  <= 1'b0;
        md2  <= 1'b0;
/* no 6-button pad yet */
        six1 <= 1'b0;
        six2 <= 1'b0;
    end
    else if (r_done)
    begin
        {md1, six1, btn1} <= w_d1;
        {md2, six2, btn2} <= w_d2;
    end
end

endmodule

/* other files keep the default net type */
`default_nettype wire
