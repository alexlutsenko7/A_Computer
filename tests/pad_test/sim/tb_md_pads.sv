/* tb_md_pads -- md_pads.v (pad board reader) + osd_joy.v (joysticks as loader keys) against pad models */
/* Pad 1: a Mega Drive 6-button pad (select edges counted, 1.5 ms timeout); pad 2: a 3-button pad or an */
/* Atari-style joystick (select ignored). Prints PASS / FAIL lines and a summary. */
`timescale 1ns/1ps
`default_nettype none

module tb_md_pads;

/* 50 MHz; the 6-button pad's timeout */
localparam integer CLK_NS      = 20;
localparam integer TIMEOUT_NS  = 1500000;
/* a scan cycle of md_pads is 5 ms: wait two */
localparam integer SETTLE_NS   = 11000000;
/* pad model buttons: {Mode, X, Y, Z, Start, C, B, A, Up, Down, Left, Right}, 1 = pressed */
localparam integer BTN_W       = 12;

reg         clk;
reg         rst_n;
reg         osd_on;
reg  [11:0] p1_btn;
reg  [11:0] p2_btn;
/* pad 2 kind: 0 = 3-button pad, 1 = Atari-style joystick */
reg         p2_atari;
reg  [4:0]  joy1_n;
reg  [4:0]  joy2_n;
wire        sel1;
wire        sel2;
reg  [5:0]  pad1_n;
reg  [5:0]  pad2_n;
wire [11:0] btn1;
wire [11:0] btn2;
wire        md1;
wire        md2;
wire        six1;
wire        six2;
wire [17:0] keys;
integer     i32_errors;
/* the 6-button pad's select edge count and the time of its last edge */
integer     i32_cnt;
realtime    t_last;
reg         sel1_d;

md_pads #(.CLK_HZ(50000000)) dut (
    .clk (clk), .rst_n (rst_n), .pad1_n (pad1_n), .pad2_n (pad2_n), .sel1 (sel1), .sel2 (sel2),
    .btn1 (btn1), .btn2 (btn2), .md1 (md1), .md2 (md2), .six1 (six1), .six2 (six2)
);
osd_joy dut2 (
    .clk (clk), .osd_on (osd_on), .joy1_n (joy1_n), .joy2_n (joy2_n), .pad1 (btn1), .pad2 (btn2),
    .md1 (md1), .md2 (md2), .keys (keys)
);

/* the clock */
initial
begin
    clk = 1'b0;
    forever
    begin
        #(CLK_NS / 2) clk = !clk;
    end
end

/* pad 1: 6-button pad; counts select edges, timeout resets the count */
initial
begin
    i32_cnt = 0;
    t_last  = 0;
    sel1_d  = 1'b1;
end
always @(sel1)
begin
    if (($realtime - t_last) > TIMEOUT_NS)
    begin
        i32_cnt = 0;
    end
    t_last  = $realtime;
    i32_cnt = (i32_cnt + 1) % 8;
end
/* the lines a 6-button pad drives: {C, B, Right, Left, Down, Up}, active low */
always @*
begin
    if (sel1 && (i32_cnt == 6))
    begin
        pad1_n = ~{p1_btn[6], p1_btn[5], p1_btn[11], p1_btn[10], p1_btn[9], p1_btn[8]};
    end
    else if (sel1)
    begin
        pad1_n = ~{p1_btn[6], p1_btn[5], p1_btn[0], p1_btn[1], p1_btn[2], p1_btn[3]};
    end
    else if (i32_cnt == 5)
    begin
        pad1_n = {~p1_btn[7], ~p1_btn[4], 4'b0000};
    end
    else if (i32_cnt == 7)
    begin
        pad1_n = {~p1_btn[7], ~p1_btn[4], 4'b1111};
    end
    else
    begin
        pad1_n = {~p1_btn[7], ~p1_btn[4], 2'b00, ~p1_btn[2], ~p1_btn[3]};
    end
end
/* pad 2: 3-button pad, or a joystick (fire on pin 6 = "B", pin 9 = "C") */
always @*
begin
    if (p2_atari)
    begin
        pad2_n = ~{p2_btn[6], p2_btn[5], p2_btn[0], p2_btn[1], p2_btn[2], p2_btn[3]};
    end
    else if (sel2)
    begin
        pad2_n = ~{p2_btn[6], p2_btn[5], p2_btn[0], p2_btn[1], p2_btn[2], p2_btn[3]};
    end
    else
    begin
        pad2_n = {~p2_btn[7], ~p2_btn[4], 2'b00, ~p2_btn[2], ~p2_btn[3]};
    end
end

/* compare a value, count a failure */
task check(input [255:0] name, input [31:0] got, input [31:0] want);
    begin
        if (got !== want)
        begin
            $display("FAIL %0s: got %h want %h", name, got, want);
            i32_errors = i32_errors + 1;
        end
        else
        begin
            $display("PASS %0s: %h", name, got);
        end
    end
endtask

/* one case: set the buttons, wait two scans, check */
task run(input [255:0] name, input [11:0] b1, input [11:0] b2, input atari, input [11:0] w1, input [11:0] w2,
         input wmd2, input [17:0] wkeys);
    begin
        p1_btn   = b1;
        p2_btn   = b2;
        p2_atari = atari;
        #(SETTLE_NS);
        check({name, " pad1"}, btn1, w1);
        check({name, " pad2"}, btn2, w2);
        check({name, " md/six"}, {md1, six1, md2, six2}, {1'b1, 1'b1, wmd2, 1'b0});
        check({name, " keys"}, keys, wkeys);
    end
endtask

initial
begin
    i32_errors = 0;
    rst_n      = 1'b0;
    osd_on     = 1'b1;
    joy1_n     = 5'b11111;
    joy2_n     = 5'b11111;
    p1_btn     = 12'd0;
    p2_btn     = 12'd0;
    p2_atari   = 1'b0;
    #(1000);
    rst_n = 1'b1;
/* nothing pressed */
    run("idle", 12'h000, 12'h000, 1'b0, 12'h000, 12'h000, 1'b1, 18'd0);
/* each button of the 6-button pad alone: Mode X Y Z Start C B A Up Down Left Right */
    run("p1 Z", 12'h100, 12'h000, 1'b0, 12'h100, 12'h000, 1'b1, 18'd0);
    run("p1 Y", 12'h200, 12'h000, 1'b0, 12'h200, 12'h000, 1'b1, 18'd0);
    run("p1 X", 12'h400, 12'h000, 1'b0, 12'h400, 12'h000, 1'b1, 18'd0);
    run("p1 Mode", 12'h800, 12'h000, 1'b0, 12'h800, 12'h000, 1'b1, 18'd0);
/* A / C / Start = Enter (bit 5), B = Back (bit 9) */
    run("p1 A", 12'h010, 12'h000, 1'b0, 12'h010, 12'h000, 1'b1, 18'h00020);
    run("p1 B", 12'h020, 12'h000, 1'b0, 12'h020, 12'h000, 1'b1, 18'h00200);
    run("p1 C", 12'h040, 12'h000, 1'b0, 12'h040, 12'h000, 1'b1, 18'h00020);
    run("p1 Start", 12'h080, 12'h000, 1'b0, 12'h080, 12'h000, 1'b1, 18'h00020);
/* directions: Up = bit 1, Down 2, Left 3, Right 4 */
    run("p1 Up", 12'h008, 12'h000, 1'b0, 12'h008, 12'h000, 1'b1, 18'h00002);
    run("p1 Down+Right", 12'h005, 12'h000, 1'b0, 12'h005, 12'h000, 1'b1, 18'h00014);
/* everything held at once (the 6-button identification must still work) */
    run("p1 all", 12'hFFF, 12'h000, 1'b0, 12'hFFF, 12'h000, 1'b1, 18'h0023E);
/* pad 2 3-button: X Y Z Mode never seen */
    run("p2 3btn A+Left", 12'h000, 12'h012, 1'b0, 12'h000, 12'h012, 1'b1, 18'h00028);
    run("p2 3btn Start+B", 12'h000, 12'h0A0, 1'b0, 12'h000, 12'h0A0, 1'b1, 18'h00220);
/* pad 2 joystick: no A / Start; fire (pin 6) = Enter, pin 9 = Back */
    run("p2 joy fire+Up", 12'h000, 12'h028, 1'b1, 12'h000, 12'h028, 1'b0, 18'h00022);
    run("p2 joy pin9", 12'h000, 12'h040, 1'b1, 12'h000, 12'h040, 1'b0, 18'h00200);
/* the DB9 joysticks: {fire, right, left, down, up} active low */
    joy1_n = 5'b01111;
    joy2_n = 5'b11101;
    run("DB9 fire + DB9-2 down", 12'h000, 12'h000, 1'b0, 12'h000, 12'h000, 1'b1, 18'h00024);
/* OSD closed: no keys */
    osd_on = 1'b0;
    run("OSD closed", 12'h0FF, 12'h000, 1'b0, 12'h0FF, 12'h000, 1'b1, 18'd0);
    if (i32_errors == 0)
    begin
        $display("ALL PASS");
    end
    else
    begin
        $display("%0d FAILURES", i32_errors);
    end
    $finish;
end

endmodule

`default_nettype wire
