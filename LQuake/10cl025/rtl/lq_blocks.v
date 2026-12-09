/* lq_blocks -- LQuake evaluation: Quake II's surface cache builder (ref_soft R_DrawSurfaceBlock8_mip0..3) in hardware */
/* */
/* Commands come through a FIFO in the CPU's order: */
/* parameter writes  {2'b01, index, value} (P_* below, the values of r_surf.c's block loop) */
/* go                {2'b11}: build the blocks with the parameters written before it */
/* flush             {2'b00}: empty the texel cache and load the colormap (P_CMAP, 32-byte aligned) into the */
/*                   unit (16 KB, 512 line reads): at a level's start, before the first go */
/* Per block of n x n pixels (n = 16 >> mip): the lightmap's corners (two words of this row of the lightmap and two of */
/* the next) give the light at the block's left and right edges and their steps per row; per row the light steps */
/* from right to left; a pixel = colormap[(light & 0xFF00) + texel]. */
/* The lightmap rows are read ahead (two-entry queue), so the blocks follow each other without waiting. */
/* Texels come through a 4 KB direct-mapped cache of 32-byte lines; the colormap is held whole (16 KB, indexed */
/* by the light row and the texel); */
/* the pixels are collected into words (byte enables) for the write port. One pixel per clock, one clock per row. */
`default_nettype none

module lq_blocks #(
/* the command FIFO's depth (log 2) */
    parameter integer CQ_BITS = 4
) (
    input  wire        clk,
    input  wire        rst_n,
/* commands */
    input  wire        c_we,
    input  wire [63:0] c_data,
    output wire        c_full,
    output wire        busy,
/* lightmap word reads */
    output reg         l_req,
    output reg  [24:2] l_addr,
    input  wire        l_valid,
    input  wire [31:0] l_data,
/* cache line fill: request a 32-byte line, then 8 words arrive (f_valid) */
    output reg         f_req,
    output reg  [24:5] f_line,
    input  wire        f_valid,
    input  wire [31:0] f_data,
/* the texel cache (lq_cache, 4 KB, through lq_accel) */
    output wire [24:0] k_ra,
    input  wire [31:0] k_q,
    input  wire        k_hit,
    output wire        k_we,
    output wire [24:2] k_waddr,
    output wire        k_twe,
    output wire        k_flush,
    input  wire        k_busy,
/* the colormap RAM (16 KB, through lq_accel): read address, word; the load's writes */
    output wire [13:2] m_ra,
    input  wire [31:0] m_q,
    output wire        m_we,
    output wire [13:2] m_waddr,
/* word writes with byte enables (held until w_ready) */
    output reg         w_req,
    output reg  [24:2] w_addr,
    output reg  [31:0] w_data,
    output reg  [3:0]  w_be,
    input  wire        w_ready
);

/* command kinds */
localparam [1:0] K_FLUSH = 2'b00;
localparam [1:0] K_PARAM = 2'b01;
localparam [1:0] K_GO = 2'b11;
/* parameters */
localparam [3:0] P_SRC = 4'd0;
localparam [3:0] P_DEST = 4'd1;
localparam [3:0] P_LIGHT = 4'd2;
localparam [3:0] P_LW = 4'd3;
localparam [3:0] P_NV = 4'd4;
localparam [3:0] P_STS = 4'd5;
localparam [3:0] P_SRB = 4'd6;
localparam [3:0] P_SMAX = 4'd7;
localparam [3:0] P_SBACK = 4'd8;
localparam [3:0] P_CMAP = 4'd9;
localparam [3:0] P_MIP = 4'd10;
localparam integer P_COUNT = 11;
/* the caches: lines (log 2), the last word of a line */
localparam integer LINE_BITS = 7;
localparam [2:0] LINE_LAST = 3'd7;
/* the colormap: its lines (log 2), the last one */
localparam integer CM_BITS = 9;
localparam [CM_BITS-1:0] CM_LAST = {CM_BITS{1'b1}};
/* the largest block (mip 0) and its shift */
localparam [4:0] N_MAX = 5'd16;
localparam [2:0] SH_MAX = 3'd4;
/* a lightmap row's second word */
localparam [24:0] WORD = 25'd4;

/* ---- the command FIFO ---- */
reg  [63:0] cq [0:(1<<CQ_BITS)-1];
reg  [CQ_BITS:0] cq_wp, cq_rp;
wire        cq_empty = (cq_wp == cq_rp);
wire [CQ_BITS:0] cq_used = cq_wp - cq_rp;
assign c_full = cq_used[CQ_BITS];
wire [63:0] cq_head = cq[cq_rp[CQ_BITS-1:0]];
always @(posedge clk)
begin
/* written */
    if (c_we && !c_full)
    begin
        cq[cq_wp[CQ_BITS-1:0]] <= c_data;
    end
end

/* ---- parameters ---- */
reg  [31:0] prm [0:P_COUNT-1];
wire [1:0]  mip = prm[P_MIP][1:0];
wire [4:0]  n_px = N_MAX >> mip;
wire [2:0]  sh = SH_MAX - {1'b0, mip};

/* ---- the lightmap reader: rows 0 .. nv, two words each, into a two-entry queue ---- */
reg         rd_run, rd_second;
reg  [24:0] rd_addr;
reg  [15:0] rd_rows;
reg  signed [31:0] rd_left;
reg  signed [31:0] lq_l [0:1], lq_r [0:1];
reg  [1:0]  lq_wp, lq_rp;
wire [1:0]  lq_used = lq_wp - lq_rp;
wire        lq_full = lq_used[1];
wire        lq_empty = (lq_wp == lq_rp);
reg         lq_pop;

/* ---- the control ---- */
localparam [2:0] C_IDLE = 3'd0, C_ROW0 = 3'd1, C_VB = 3'd2, C_RS = 3'd3, C_PIX = 3'd4, C_END = 3'd5;
reg  [2:0]  cs;
reg         go, flush;
reg  [15:0] vb;
reg  [4:0]  row, bx;
reg  [24:0] psrc, pdst;
reg  signed [31:0] rl, rr, ll, lr, lls, lrs, lstep, light;
/* the row after this one */
wire signed [31:0] ll_n = ll + lls;
wire signed [31:0] lr_n = lr + lrs;
wire [24:0] psrc_n = psrc + prm[P_STS][24:0];
wire [24:0] psrc_w = (psrc_n >= prm[P_SMAX][24:0]) ? (psrc_n - prm[P_SBACK][24:0]) : psrc_n;

/* ---- the pixel pipeline: 1 issue, 2 texel read, 3 colormap read ---- */
reg         v1, v2, v3;
reg  [24:0] a1, a2, d1, d2, d3;
reg  [13:0] c3;
reg  [7:0]  t1, t2;
/* the colormap's load: running, the line */
reg         cl_run;
reg  [CM_BITS-1:0] cl_i;
/* the cache's and the colormap's words */
wire [31:0] sq = k_q;
wire [31:0] cq_d = m_q;
/* a miss: fill state, the cache being filled, the line's address */
localparam [1:0] M_RUN = 2'd0, M_FILL = 2'd1, M_REREAD = 2'd2;
reg  [1:0]  ms_st;
reg         fsel;
reg  [2:0]  fw;
wire        hit2 = k_hit;
wire        wbusy = w_req && !w_ready;
wire        stall = (ms_st != M_RUN) || (v2 && !hit2) || wbusy;
/* the texel in stage 2 and its colormap entry (light row, texel) */
wire [7:0]  pix2 = sq[{a2[1:0], 3'd0} +: 8];
wire [13:0] c2 = {t2[5:0], pix2};
/* the RAMs' addresses: the held ones while stalled */
wire [24:0] ra_s = stall ? a2 : a1;
wire [13:0] ra_c = stall ? c3 : c2;
/* the write combiner: the word being collected */
reg         wc_v;
reg  [24:2] wc_a;
reg  [31:0] wc_d;
reg  [3:0]  wc_be;
wire [7:0]  pix3 = cq_d[{c3[1:0], 3'd0} +: 8];

/* the RAMs read every clock (lq_accel); a texel line's words, the line marked after its last; the colormap's */
assign k_ra    = ra_s;
assign m_ra    = ra_c[13:2];
assign k_we    = f_valid && (ms_st == M_FILL) && !fsel;
assign k_waddr = {f_line, fw};
assign k_twe   = k_we && (fw == LINE_LAST);
assign m_we    = f_valid && (ms_st == M_FILL) && fsel;
assign m_waddr = {cl_i, fw};
/* the flush command: the texel cache emptied (the colormap is loaded after it) */
assign k_flush = (cs == C_IDLE) && !cq_empty && !cl_run && !k_busy && (cq_head[63:62] == K_FLUSH);

always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
        cs      <= C_IDLE;
        cq_wp   <= {(CQ_BITS+1){1'b0}};
        cq_rp   <= {(CQ_BITS+1){1'b0}};
        rd_run  <= 1'b0;
        l_req   <= 1'b0;
        lq_wp   <= 2'd0;
        lq_rp   <= 2'd0;
        v1      <= 1'b0;
        v2      <= 1'b0;
        v3      <= 1'b0;
        ms_st   <= M_RUN;
        f_req   <= 1'b0;
        fw      <= 3'd0;
        fsel    <= 1'b0;
        cl_run  <= 1'b0;
        cl_i    <= {CM_BITS{1'b0}};
        wc_v    <= 1'b0;
        w_req   <= 1'b0;
    end
    else
    begin
/* the FIFO's write pointer */
        if (c_we && !c_full)
        begin
            cq_wp <= cq_wp + 1'b1;
        end

/* the lightmap reader: one word at a time, a row's pair into the queue */
        if (rd_run && !l_req && !lq_full)
        begin
            l_req  <= 1'b1;
            l_addr <= rd_second ? (rd_addr[24:2] + 23'd1) : rd_addr[24:2];
        end
        if (l_req && l_valid)
        begin
            l_req <= 1'b0;
            if (!rd_second)
            begin
                rd_left   <= l_data;
                rd_second <= 1'b1;
            end
            else
            begin
                lq_l[lq_wp[0]] <= rd_left;
                lq_r[lq_wp[0]] <= l_data;
                lq_wp     <= lq_wp + 2'd1;
                rd_second <= 1'b0;
                rd_addr   <= rd_addr + {prm[P_LW][22:0], 2'b00};
                rd_rows   <= rd_rows - 16'd1;
                if (rd_rows == 16'd0)
                begin
                    rd_run <= 1'b0;
                end
            end
        end
        if (lq_pop)
        begin
            lq_rp <= lq_rp + 2'd1;
        end

/* the control */
        lq_pop <= 1'b0;
        case (cs)
/* the next command */
            C_IDLE:
                if (!cq_empty && !cl_run && !k_busy)
                begin
                    cq_rp <= cq_rp + 1'b1;
                    if (cq_head[63:62] == K_PARAM)
                    begin
                        prm[cq_head[35:32]] <= cq_head[31:0];
                    end
                    else if (cq_head[63:62] == K_FLUSH)
                    begin
                        cl_run <= 1'b1;
                        cl_i   <= {CM_BITS{1'b0}};
                    end
                    else if (cq_head[63:62] == K_GO)
                    begin
                        rd_run    <= 1'b1;
                        rd_second <= 1'b0;
                        rd_addr   <= prm[P_LIGHT][24:0];
                        rd_rows   <= prm[P_NV][15:0];
                        lq_wp     <= 2'd0;
                        lq_rp     <= 2'd0;
                        psrc      <= prm[P_SRC][24:0];
                        pdst      <= prm[P_DEST][24:0];
                        vb        <= 16'd0;
                        cs        <= C_ROW0;
                    end
                end
/* the lightmap's first row */
            C_ROW0:
                if (!lq_empty && !lq_pop)
                begin
                    rl     <= lq_l[lq_rp[0]];
                    rr     <= lq_r[lq_rp[0]];
                    lq_pop <= 1'b1;
                    cs     <= C_VB;
                end
/* a block: its top row's light and the steps to the next row of the lightmap */
            C_VB:
                if (vb == prm[P_NV][15:0])
                begin
                    cs <= C_END;
                end
                else if (!lq_empty && !lq_pop)
                begin
                    ll     <= rl;
                    lr     <= rr;
                    lls    <= (lq_l[lq_rp[0]] - rl) >>> sh;
                    lrs    <= (lq_r[lq_rp[0]] - rr) >>> sh;
                    rl     <= lq_l[lq_rp[0]];
                    rr     <= lq_r[lq_rp[0]];
                    lq_pop <= 1'b1;
                    row    <= 5'd0;
                    cs     <= C_RS;
                end
/* a row: the light from right to left */
            C_RS:
            begin
                lstep <= (ll - lr) >>> sh;
                light <= lr;
                bx    <= n_px - 5'd1;
                cs    <= C_PIX;
            end
/* its pixels, one per clock */
            C_PIX:
                if (!stall)
                begin
                    light <= light + lstep;
                    bx    <= bx - 5'd1;
                    if (bx == 5'd0)
                    begin
                        ll   <= ll_n;
                        lr   <= lr_n;
                        pdst <= pdst + prm[P_SRB][24:0];
                        row  <= row + 5'd1;
                        if (row == (n_px - 5'd1))
                        begin
                            psrc <= psrc_w;
                            vb   <= vb + 16'd1;
                            cs   <= C_VB;
                        end
                        else
                        begin
                            psrc <= psrc_n;
                            cs   <= C_RS;
                        end
                    end
                end
/* the pipeline empty, the last word written: done */
            C_END:
                if (!v1 && !v2 && !v3 && !wc_v && !w_req && (ms_st == M_RUN))
                begin
                    cs <= C_IDLE;
                end
            default: cs <= C_IDLE;
        endcase

/* a word written */
        if (w_req && w_ready)
        begin
            w_req <= 1'b0;
        end
/* the colormap's lines, or a texel miss */
        case (ms_st)
            M_RUN:
                if (cl_run)
                begin
                    f_req  <= 1'b1;
                    f_line <= prm[P_CMAP][24:5] + {11'd0, cl_i};
                    fsel   <= 1'b1;
                    fw     <= 3'd0;
                    ms_st  <= M_FILL;
                end
                else if (!wbusy && v2 && !hit2)
                begin
                    f_req  <= 1'b1;
                    f_line <= a2[24:5];
                    fsel   <= 1'b0;
                    fw     <= 3'd0;
                    ms_st  <= M_FILL;
                end
            M_FILL:
            begin
                f_req <= 1'b0;
                if (f_valid)
                begin
                    fw <= fw + 3'd1;
                    if (fw == LINE_LAST)
                    begin
/* the colormap's next line */
                        if (fsel)
                        begin
                            cl_i <= cl_i + 1'b1;
                            if (cl_i == CM_LAST)
                            begin
                                cl_run <= 1'b0;
                            end
                        end
                        ms_st <= M_REREAD;
                    end
                end
            end
/* one clock for the RAMs to read the stalled addresses again */
            default: ms_st <= M_RUN;
        endcase
/* the pipeline moves */
        if (!stall)
        begin
/* stage 3 out: into the word being collected, or the collected word out first */
            if (v3)
            begin
                if (wc_v && (wc_a != d3[24:2]))
                begin
                    w_req  <= 1'b1;
                    w_addr <= wc_a;
                    w_data <= wc_d;
                    w_be   <= wc_be;
                    wc_be  <= 4'b0001 << d3[1:0];
                end
                else
                begin
                    wc_be <= wc_be | (4'b0001 << d3[1:0]);
                end
                if (!wc_v)
                begin
                    wc_be <= 4'b0001 << d3[1:0];
                end
                wc_v <= 1'b1;
                wc_a <= d3[24:2];
                wc_d[{d3[1:0], 3'd0} +: 8] <= pix3;
            end
            else if (wc_v && (cs == C_END) && !v1 && !v2)
            begin
/* the command's last word */
                w_req  <= 1'b1;
                w_addr <= wc_a;
                w_data <= wc_d;
                w_be   <= wc_be;
                wc_v   <= 1'b0;
            end
            v3 <= v2;
            c3 <= c2;
            d3 <= d2;
            v2 <= v1;
            a2 <= a1;
            t2 <= t1;
            d2 <= d1;
            v1 <= (cs == C_PIX);
            a1 <= psrc + {20'd0, bx};
            t1 <= light[15:8];
            d1 <= pdst + {20'd0, bx};
        end
    end

/* idle: nothing queued, read, issued or unwritten */
assign busy = !cq_empty || cl_run || (cs != C_IDLE) || rd_run || v1 || v2 || v3 || wc_v || w_req || (ms_st != M_RUN);

endmodule

`default_nettype wire
