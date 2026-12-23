/* am_sdram_model -- LAmiga simulation: a behavioural W9825G6KH for the Minimig SDRAM controller */
/* (sdram_ctrl.v): mode register (CAS latency 2 / 3, burst length 1 / 2 / 4 / 8), ACTIVE, READ / WRITE */
/* with and without auto precharge, PRECHARGE, REFRESH. Read data leave T_AC after the clock edge */
/* (as the real chip's access time), write data are taken at the edge, DQM masks written bytes; the mode */
/* register's A9 makes writes single words. */
/* The memory is sparse (only the words written exist; others read as 0). Timing is not checked */
/* (DDR_TEST/ep4_ce15/sim/sdram_model.sv does that for our own controller). */
`timescale 1ns/1ps
`default_nettype none

module am_sdram_model #(
/* access time after the clock edge (ns) */
    parameter real T_AC = 5.4
)(
    input  wire        clk,
    input  wire        cke,
    input  wire        cs_n,
    input  wire        ras_n,
    input  wire        cas_n,
    input  wire        we_n,
    input  wire [1:0]  ba,
    input  wire [12:0] a,
    input  wire [1:0]  dqm,
    inout  wire [15:0] dq
);

/* command codes {ras, cas, we} */
localparam [2:0] C_MRS = 3'b000, C_REF = 3'b001, C_PRE = 3'b010, C_ACT = 3'b011, C_WR = 3'b100, C_RD = 3'b101;
/* pipeline depth for read data */
localparam integer PIPE = 8;

/* the memory: {bank, row, column} -> word */
logic [15:0] mem [logic [23:0]];
/* open rows */
logic [12:0] row [0:3];
/* mode */
integer      cl = 3;
integer      bl = 4;
/* write burst mode (A9): 1 = single-location writes */
logic        wr_single = 1'b0;
/* burst in progress: reading / writing, its bank, row, column, words left */
logic        rd_on = 1'b0, wr_on = 1'b0;
logic [1:0]  b_bank;
logic [12:0] b_row;
logic [8:0]  b_col;
integer      b_left = 0;
/* read pipeline: valid and data per clock of latency */
logic        rp_v [0:PIPE-1];
logic [15:0] rp_d [0:PIPE-1];
/* the pins' driver */
logic [15:0] dq_out = 16'h0000;
logic        dq_oe = 1'b0;
integer      i;
logic [2:0]  cmd;
logic [23:0] key;
integer      dbg_n_rd = 0, dbg_n_wr = 0;

assign dq = dq_oe ? dq_out : 16'hzzzz;

initial
begin
    for (i = 0; i < PIPE; i = i + 1)
    begin
        rp_v[i] = 1'b0;
        rp_d[i] = 16'h0000;
    end
end

/* one word of the memory */
function automatic logic [15:0] rd_word(input logic [1:0] bk, input logic [12:0] r, input logic [8:0] c);
    logic [23:0] k;
begin
    k = {bk, r, c};
    rd_word = mem.exists(k) ? mem[k] : 16'h0000;
end
endfunction

always @(posedge clk)
begin
    cmd = {ras_n, cas_n, we_n};
/* the read pipeline moves on; its head goes to the pins after T_AC */
    for (i = PIPE - 1; i > 0; i = i - 1)
    begin
        rp_v[i] = rp_v[i - 1];
        rp_d[i] = rp_d[i - 1];
    end
    rp_v[0] = 1'b0;
/* a burst going on: its next word */
    if (rd_on)
    begin
        rp_v[0] = 1'b1;
        rp_d[0] = rd_word(b_bank, b_row, b_col);
        b_col   = {b_col[8:2], b_col[1:0] + 2'd1};
        b_left  = b_left - 1;
        if (b_left == 0)
        begin
            rd_on = 1'b0;
        end
    end
    if (wr_on)
    begin
        key = {b_bank, b_row, b_col};
        mem[key] = {dqm[1] ? rd_word(b_bank, b_row, b_col)[15:8] : dq[15:8], dqm[0] ? rd_word(b_bank, b_row, b_col)[7:0] : dq[7:0]};
        b_col  = {b_col[8:2], b_col[1:0] + 2'd1};
        b_left = b_left - 1;
        if (b_left == 0)
        begin
            wr_on = 1'b0;
        end
    end
/* a new command */
    if (cke && !cs_n)
    begin
        case (cmd)
            C_MRS:
            begin
                cl = a[6:4];
                bl = (a[2:0] == 3'd0) ? 1 : ((a[2:0] == 3'd1) ? 2 : ((a[2:0] == 3'd2) ? 4 : 8));
                wr_single = a[9];
                $display("%t AM_SDRAM: mode CL=%0d BL=%0d single writes=%b", $time, cl, bl, wr_single);
            end
            C_ACT: row[ba] = a;
            C_RD:
            begin
                if (dbg_n_rd < 40 && $time > 388us)
                begin
                    $display("%t AM_SDRAM: READ  bank %0d row %h col %h -> %h", $time, ba, row[ba], a[8:0], rd_word(ba, row[ba], a[8:0]));
                    dbg_n_rd = dbg_n_rd + 1;
                end
/* the first word now, the others in the next clocks */
                wr_on  = 1'b0;
                b_bank = ba;
                b_row  = row[ba];
                b_col  = a[8:0];
                rp_v[0] = 1'b1;
                rp_d[0] = rd_word(b_bank, b_row, b_col);
                b_col  = {b_col[8:2], b_col[1:0] + 2'd1};
                b_left = bl - 1;
                rd_on  = b_left != 0;
            end
            C_WR:
            begin
                if (dbg_n_wr < 16 && $time > 60us && $time < 368us)
                begin
                    $display("%t AM_SDRAM: WRITE bank %0d row %h col %h <- %h dqm %b", $time, ba, row[ba], a[8:0], dq, dqm);
                    dbg_n_wr = dbg_n_wr + 1;
                end
                rd_on  = 1'b0;
                b_bank = ba;
                b_row  = row[ba];
                b_col  = a[8:0];
                key    = {b_bank, b_row, b_col};
                mem[key] = {dqm[1] ? rd_word(b_bank, b_row, b_col)[15:8] : dq[15:8], dqm[0] ? rd_word(b_bank, b_row, b_col)[7:0] : dq[7:0]};
                b_col  = {b_col[8:2], b_col[1:0] + 2'd1};
                b_left = wr_single ? 0 : bl - 1;
                wr_on  = b_left != 0;
            end
            default: ;
        endcase
    end
/* the word CL - 1 clocks after its READ edge leaves T_AC after this edge (valid at the next edge) */
    if (rp_v[cl - 1])
    begin
        dq_out <= #(T_AC) rp_d[cl - 1];
        dq_oe  <= #(T_AC) 1'b1;
    end
    else
    begin
        dq_oe <= #(T_AC) 1'b0;
    end
end

endmodule

`default_nettype wire
