/* dk_accel -- LDuke: the drawing unit: the Build engine's wall columns, masked wall columns and floor / ceiling */
/* rows, and the copy of the finished picture (sw/port/dk_accel.c sends the commands; sw/common/lduke_hw.h */
/* describes them; sim/model/dk_accel_model.c is the same in C) */
/* */
/* Commands (64 bits, from the CPU through dk_soc's registers) wait in a FIFO of 256 and are done in order: */
/* flush (both caches emptied), a parameter (index [36:32]), a drawing ([61:60] the operation, [59:48] the count, */
/* [24:0] the destination's byte address): */
/*   VLINE / MVLINE: count rows of four columns: pixel = PAL[i][TEX[i][VPL[i] >> SHIFT]] (MVLINE: texel 255 is */
/*                   not drawn), the columns' places step by VIN[i] per row, a row is BPL bytes below the last */
/*   HLINE:          count pixels leftwards: texel = TEX0[((i5 >> SHIFT[4:0]) << SHIFT[12:8]) | */
/*                   (i4 >> (32 - SHIFT[12:8]))], pixel = PAL0[texel]; i5 -= VIN0, i4 -= VIN1 (i5 = VPL0, i4 = VPL1) */
/*   COPY:           count 32-byte lines from TEX0 to the destination */
/* The parameters stay as written: the unit steps copies of the places. */
/* Per pixel (about 7 clocks): the texel's address, the texel through the 8 KB texel cache, the shade table's */
/* byte through the 8 KB shade cache (lq_cache, direct-mapped, 32-byte lines; a miss fills the line from the */
/* SDRAM), the byte into the word collector. Pixel bytes become words with byte enables (one word per four */
/* bytes of the same word) for lq_bus's write FIFO. The copy reads a line into a buffer, then writes it. */
/* busy: commands waiting, a command running, a fill or a write not yet in the SDRAM. */
`default_nettype none

module dk_accel (
    input  wire        clk,
    input  wire        rst_n,
/* commands from the CPU */
    input  wire        c_we,
    input  wire [63:0] c_data,
    output wire        c_full,
    output wire        busy,
/* the SDRAM side's port (lq_bus): line reads */
    output reg         a_tgl,
    output reg  [24:2] a_addr,
    input  wire        a_valid,
    input  wire [31:0] a_rdat,
/* writes */
    output reg         a_wr,
    output reg  [24:2] a_waddr,
    output reg  [31:0] a_wdat,
    output reg  [3:0]  a_wbe,
    input  wire        a_wfull,
    input  wire        a_wempty
);

/* the FIFO's depth (log 2) */
localparam integer CQ_BITS = 8;
/* command kinds (bits 63:62), operations (bits 61:60) */
localparam [1:0] K_FLUSH = 2'b00, K_PARAM = 2'b01, K_DRAW = 2'b10;
localparam [1:0] OP_VLINE = 2'd0, OP_MVLINE = 2'd1, OP_HLINE = 2'd2, OP_COPY = 2'd3;
/* the parameters */
localparam [4:0] P_TEX0 = 5'd0, P_VPL0 = 5'd4, P_VIN0 = 5'd8, P_PAL0 = 5'd12, P_SHIFT = 5'd16, P_BPL = 5'd17;
localparam [4:0] P_COUNT = 5'd18;
/* the masked texel; the words of a line */
localparam [7:0] TRANSPARENT = 8'hFF;
localparam [2:0] LINE_LAST = 3'd7;
/* a line's bytes (the copy's step) */
localparam [24:0] LINE_BYTES = 25'd32;
/* the states */
localparam [3:0] S_IDLE = 4'd0, S_A0 = 4'd1, S_A1 = 4'd2, S_T0 = 4'd3, S_T1 = 4'd4, S_TF = 4'd5, S_P0 = 4'd6,
                 S_P1 = 4'd7, S_PF = 4'd8, S_W = 4'd9, S_NEXT = 4'd10, S_C0 = 4'd11, S_C1 = 4'd12, S_C2 = 4'd13;

/* ---- the command FIFO ---- */
reg  [63:0] cq [0:(1<<CQ_BITS)-1];
reg  [CQ_BITS:0] cq_wp, cq_rp;
wire [CQ_BITS:0] cq_used = cq_wp - cq_rp;
wire        cq_empty = (cq_wp == cq_rp);
assign c_full = cq_used[CQ_BITS];
/* the head (registered: valid the clock after the read pointer moved) */
reg  [63:0] cq_head;
always @(posedge clk)
begin
/* written; the head read */
    if (c_we && !c_full)
    begin
        cq[cq_wp[CQ_BITS-1:0]] <= c_data;
    end
    cq_head <= cq[cq_rp[CQ_BITS-1:0]];
end

/* the line words, registered with their valid */
reg  [31:0] rd_q;
reg         rd_v;
always @(posedge clk)
begin
    rd_q <= a_rdat;
end

/* ---- the parameters ---- */
reg  [31:0] p [0:P_COUNT-1];

/* ---- the state ---- */
reg  [3:0]  st;
reg  [1:0]  op;
reg  [11:0] cnt, row;
reg  [1:0]  col;
/* the places (VLINE: four; HLINE: i5 in vpl[0], i4 in vpl[1]) */
reg  [31:0] vpl [0:3];
/* the row's start, the pixel's place (HLINE), the texel's and the shade's address */
reg  [24:0] rowa, da, ta, pa;
/* the HLINE source's two shifted parts */
reg  [31:0] hs_a, hs_b;
/* the fill: requested, words in */
reg         f_req;
reg  [2:0]  f_k;
/* the texel, the pixel */
reg  [7:0]  texel, pix;
/* the copy: source, destination, its buffer, word index */
reg  [24:0] c_src, c_dst;
reg  [31:0] cbuf [0:7];
reg  [2:0]  c_k;

/* the current column's parameters, the shifts */
wire [31:0] p_tex = p[P_TEX0 + {3'd0, col}];
wire [31:0] p_vin = p[P_VIN0 + {3'd0, col}];
wire [31:0] p_pal = p[P_PAL0 + {3'd0, col}];
wire [4:0]  sh    = p[P_SHIFT][4:0];
wire [4:0]  hbits = p[P_SHIFT][12:8];
wire [31:0] cur_vpl = vpl[col];

/* ---- the two caches ---- */
wire [31:0] tc_q, pc_q;
wire        tc_hit, pc_hit, tc_busy, pc_busy;
reg         c_fl;
/* fill writes: into the cache the state fills */
wire        f_we = rd_v && ((st == S_TF) || (st == S_PF));
wire [24:2] f_waddr = {((st == S_TF) ? ta[24:5] : pa[24:5]), f_k};
wire        f_last = f_we && (f_k == LINE_LAST);
lq_cache #(.LINE_BITS(8)) u_tc (
    .clk(clk), .rst_n(rst_n), .flush(c_fl), .busy(tc_busy), .ra(ta), .q(tc_q), .hit(tc_hit),
    .w_we(f_we && (st == S_TF)), .w_addr(f_waddr), .w_be(4'b1111), .w_d(rd_q), .t_we(f_last && (st == S_TF)), .t_line(ta[24:5])
);
lq_cache #(.LINE_BITS(8)) u_pc (
    .clk(clk), .rst_n(rst_n), .flush(c_fl), .busy(pc_busy), .ra(pa), .q(pc_q), .hit(pc_hit),
    .w_we(f_we && (st == S_PF)), .w_addr(f_waddr), .w_be(4'b1111), .w_d(rd_q), .t_we(f_last && (st == S_PF)), .t_line(pa[24:5])
);
/* the byte of a cache word */
wire [7:0]  tc_byte = tc_q[{ta[1:0], 3'd0} +: 8];
wire [7:0]  pc_byte = pc_q[{pa[1:0], 3'd0} +: 8];

/* ---- the word collector and the write port ---- */
reg         cw_v, sw_v;
reg  [24:2] cw_a, sw_a;
reg  [31:0] cw_d, sw_d;
reg  [3:0]  cw_be, sw_be;
/* the pixel's byte address */
wire [24:0] w_addr = (op == OP_HLINE) ? da : (rowa + {23'd0, col});
wire        cw_other = cw_v && (cw_a != w_addr[24:2]);
/* a byte is taken unless it starts a new word while the finished one still waits */
wire        w_ready = !(cw_other && sw_v);
/* the write port: pixel words, or the copy's words */
wire        g_s = !a_wfull && sw_v;
wire        g_c = !a_wfull && !sw_v && (st == S_C2);

/* ---- dispatch ---- */
reg         hd_v;
wire [1:0]  hd_kind = cq_head[63:62];
wire        hd_go = hd_v && (st == S_IDLE) && !tc_busy && !pc_busy;

always @(posedge clk or negedge rst_n)
/* reset: idle, the FIFO empty, the parameters 0 */
    if (!rst_n)
    begin
        cq_wp  <= {(CQ_BITS+1){1'b0}};
        cq_rp  <= {(CQ_BITS+1){1'b0}};
        hd_v   <= 1'b0;
        st     <= S_IDLE;
        op     <= OP_VLINE;
        cnt    <= 12'd0;
        row    <= 12'd0;
        col    <= 2'd0;
        rowa   <= 25'd0;
        da     <= 25'd0;
        ta     <= 25'd0;
        pa     <= 25'd0;
        hs_a   <= 32'd0;
        hs_b   <= 32'd0;
        f_req  <= 1'b0;
        f_k    <= 3'd0;
        texel  <= 8'd0;
        pix    <= 8'd0;
        c_src  <= 25'd0;
        c_dst  <= 25'd0;
        c_k    <= 3'd0;
        c_fl   <= 1'b0;
        rd_v   <= 1'b0;
        a_tgl  <= 1'b0;
        a_addr <= 23'd0;
        a_wr   <= 1'b0;
        a_waddr <= 23'd0;
        a_wdat <= 32'd0;
        a_wbe  <= 4'd0;
        cw_v   <= 1'b0;
        sw_v   <= 1'b0;
        cw_a   <= 23'd0;
        sw_a   <= 23'd0;
        cw_d   <= 32'd0;
        sw_d   <= 32'd0;
        cw_be  <= 4'd0;
        sw_be  <= 4'd0;
        p[0]  <= 32'd0; p[1]  <= 32'd0; p[2]  <= 32'd0; p[3]  <= 32'd0; p[4]  <= 32'd0; p[5]  <= 32'd0;
        p[6]  <= 32'd0; p[7]  <= 32'd0; p[8]  <= 32'd0; p[9]  <= 32'd0; p[10] <= 32'd0; p[11] <= 32'd0;
        p[12] <= 32'd0; p[13] <= 32'd0; p[14] <= 32'd0; p[15] <= 32'd0; p[16] <= 32'd0; p[17] <= 32'd0;
        vpl[0] <= 32'd0; vpl[1] <= 32'd0; vpl[2] <= 32'd0; vpl[3] <= 32'd0;
    end
    else
    begin
/* in; one-clock strobes; the line words' valid */
        if (c_we && !c_full)
        begin
            cq_wp <= cq_wp + 1'b1;
        end
        c_fl <= 1'b0;
        rd_v <= a_valid;
/* the head valid one clock after the pointer moved */
        hd_v <= !cq_empty && !hd_go && !(hd_v && hd_go);
/* ---- the write port ---- */
        a_wr <= g_s || g_c;
        if (g_s)
        begin
            a_waddr <= sw_a;
            a_wdat  <= sw_d;
            a_wbe   <= sw_be;
            sw_v    <= 1'b0;
        end
        else
        begin
/* the copy's word */
            a_waddr <= c_dst[24:2] + {20'd0, c_k};
            a_wdat  <= cbuf[c_k];
            a_wbe   <= 4'b1111;
        end
/* the collector's last word out when nothing is drawn */
        if ((st == S_IDLE) && !hd_go && cw_v && !sw_v)
        begin
            sw_v  <= 1'b1;
            sw_a  <= cw_a;
            sw_d  <= cw_d;
            sw_be <= cw_be;
            cw_v  <= 1'b0;
        end
/* ---- the states ---- */
        case (st)
            S_IDLE:
                if (hd_go)
                begin
/* a command taken */
                    cq_rp <= cq_rp + 1'b1;
                    op    <= cq_head[61:60];
                    cnt   <= cq_head[59:48];
                    row   <= 12'd0;
                    col   <= 2'd0;
                    rowa  <= cq_head[24:0];
                    da    <= cq_head[24:0];
                    c_dst <= cq_head[24:0];
                    c_src <= p[P_TEX0][24:0];
                    vpl[0] <= p[P_VPL0];
                    vpl[1] <= p[P_VPL0 + 5'd1];
                    vpl[2] <= p[P_VPL0 + 5'd2];
                    vpl[3] <= p[P_VPL0 + 5'd3];
                    if (hd_kind == K_FLUSH)
                    begin
                        c_fl <= 1'b1;
                    end
                    if ((hd_kind == K_PARAM) && (cq_head[36:32] < P_COUNT))
                    begin
/* a parameter */
                        p[cq_head[36:32]] <= cq_head[31:0];
                    end
                    if ((hd_kind == K_DRAW) && (cq_head[59:48] != 12'd0))
                    begin
                        st <= (cq_head[61:60] == OP_COPY) ? S_C0 : S_A0;
                    end
                end
/* the texel's address: the source's parts (HLINE) */
            S_A0:
            begin
                hs_a <= (vpl[0] >> sh) << hbits;
                hs_b <= vpl[1] >> (5'd0 - hbits);
                st   <= S_A1;
            end
            S_A1:
            begin
/* the address; the cache reads it in S_T0 */
                ta <= (op == OP_HLINE) ? (p[P_TEX0][24:0] + (hs_a[24:0] | hs_b[24:0])) : (p_tex[24:0] + (cur_vpl >> sh));
                st <= S_T0;
            end
            S_T0: st <= S_T1;
            S_T1:
                if (!tc_hit)
                begin
/* a miss: the line */
                    st <= S_TF;
                end
                else if ((op == OP_MVLINE) && (tc_byte == TRANSPARENT))
                begin
                    st <= S_NEXT;
                end
                else
                begin
/* the shade table's byte */
                    texel <= tc_byte;
                    pa    <= ((op == OP_HLINE) ? p[P_PAL0][24:0] : p_pal[24:0]) + {17'd0, tc_byte};
                    st    <= S_P0;
                end
            S_P0: st <= S_P1;
            S_P1:
                if (!pc_hit)
                begin
                    st <= S_PF;
                end
                else
                begin
/* the pixel */
                    pix <= pc_byte;
                    st  <= S_W;
                end
/* a line fill (texel or shade cache): request, 8 words, then the read again */
            S_TF, S_PF:
                if (!f_req)
                begin
                    f_req  <= 1'b1;
                    f_k    <= 3'd0;
                    a_addr <= {((st == S_TF) ? ta[24:5] : pa[24:5]), 3'd0};
                    a_tgl  <= !a_tgl;
                end
                else if (rd_v)
                begin
                    f_k <= f_k + 3'd1;
                    if (f_k == LINE_LAST)
                    begin
/* the line is in */
                        f_req <= 1'b0;
                        st    <= (st == S_TF) ? S_T0 : S_P0;
                    end
                end
/* the pixel into the collector */
            S_W:
                if (w_ready)
                begin
                    if (cw_other)
                    begin
                        sw_v  <= 1'b1;
                        sw_a  <= cw_a;
                        sw_d  <= cw_d;
                        sw_be <= cw_be;
                    end
                    cw_be <= (!cw_v || cw_other) ? (4'b0001 << w_addr[1:0]) : (cw_be | (4'b0001 << w_addr[1:0]));
                    cw_v  <= 1'b1;
                    cw_a  <= w_addr[24:2];
                    cw_d[{w_addr[1:0], 3'd0} +: 8] <= pix;
                    st    <= S_NEXT;
                end
/* the next pixel */
            S_NEXT:
                if (op == OP_HLINE)
                begin
                    vpl[0] <= vpl[0] - p[P_VIN0];
                    vpl[1] <= vpl[1] - p[P_VIN0 + 5'd1];
                    da     <= da - 25'd1;
                    row    <= row + 12'd1;
                    st     <= ((row + 12'd1) == cnt) ? S_IDLE : S_A0;
                end
                else
                begin
/* the column's next place; the next column, or the next row */
                    vpl[col] <= cur_vpl + p_vin;
                    col      <= col + 2'd1;
                    if (col == 2'd3)
                    begin
                        row  <= row + 12'd1;
                        rowa <= rowa + p[P_BPL][24:0];
                        st   <= ((row + 12'd1) == cnt) ? S_IDLE : S_A0;
                    end
                    else
                    begin
                        st <= S_A0;
                    end
                end
/* the copy: when the collector's words are out, a line into the buffer */
            S_C0:
                if (!cw_v && !sw_v && !a_wr && !f_req)
                begin
                    f_req  <= 1'b1;
                    c_k    <= 3'd0;
                    a_addr <= c_src[24:2];
                    a_tgl  <= !a_tgl;
                    st     <= S_C1;
                end
            S_C1:
                if (rd_v)
                begin
                    cbuf[c_k] <= rd_q;
                    c_k       <= c_k + 3'd1;
                    if (c_k == LINE_LAST)
                    begin
                        f_req <= 1'b0;
                        st    <= S_C2;
                    end
                end
            S_C2:
                if (g_c)
                begin
/* its words out (the write port takes one per clock) */
                    c_k <= c_k + 3'd1;
                    if (c_k == LINE_LAST)
                    begin
                        c_src <= c_src + LINE_BYTES;
                        c_dst <= c_dst + LINE_BYTES;
                        row   <= row + 12'd1;
                        st    <= ((row + 12'd1) == cnt) ? S_IDLE : S_C0;
                    end
                end
            default: st <= S_IDLE;
        endcase
    end

/* busy: commands queued or running, the collector's words, writes not yet in the SDRAM, the caches' sweep */
assign busy = !cq_empty || hd_v || (st != S_IDLE) || cw_v || sw_v || a_wr || !a_wempty || f_req || tc_busy || pc_busy;

endmodule

`default_nettype wire
