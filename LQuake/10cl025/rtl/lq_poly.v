/* lq_poly -- LQuake: Quake II's model triangle spans (ref_soft R_PolysetDrawSpans8_Opaque) in hardware */
/* */
/* Commands (through a FIFO, in the CPU's order): */
/* parameter writes  {2'b01, index, value} (P_* below: r_polyse.c's variables for this triangle) */
/* go                {2'b11}: draw the span packages from P_PK on (32 bytes each, 32-byte aligned, the list ends */
/*                   with count = -999999) */
/* Per package: lcount = d_aspancount - count, the error term steps d_aspancount; lcount pixels from the */
/* package's start: z test against the z buffer (16 bits), texel from the skin, colormap[light row, texel], */
/* pixel and z written where the test passes; the steps per pixel as the software's. */
/* The infrared goggles' table (irtable) is not done here: the CPU draws those triangles itself. */
/* Packages are read one ahead (fill port); the skin through the 8 KB cache, the z buffer through the 4 KB */
/* cache (this unit's z writes go into it too), the colormap from the 16 KB RAM (lq_accel's, loaded by */
/* lq_blocks). Pixel bytes and z half words are collected into words for the write port. */
`default_nettype none

module lq_poly #(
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
/* line fill: request a 32-byte line, then 8 words arrive (f_valid) */
    output reg         f_req,
    output reg  [24:5] f_line,
    input  wire        f_valid,
    input  wire [31:0] f_data,
/* the skin cache (8 KB) */
    output wire [24:0] k_ra,
    input  wire [31:0] k_q,
    input  wire        k_hit,
    output wire        k_we,
    output wire [24:2] k_waddr,
    output wire        k_twe,
    input  wire        k_busy,
/* the z cache (4 KB): a fill's words or a z write */
    output wire [24:0] z_ra,
    input  wire [31:0] z_q,
    input  wire        z_hit,
    output wire        z_we,
    output wire [24:2] z_waddr,
    output wire [3:0]  z_be,
    output wire [31:0] z_wd,
    output wire        z_twe,
    input  wire        z_busy,
/* the colormap RAM */
    output wire [13:2] m_ra,
    input  wire [31:0] m_q,
/* word writes with byte enables (held until w_ready) */
    output reg         w_req,
    output reg  [24:2] w_addr,
    output reg  [31:0] w_data,
    output reg  [3:0]  w_be,
    input  wire        w_ready
);

/* command kinds */
localparam [1:0] K_PARAM = 2'b01;
localparam [1:0] K_GO = 2'b11;
/* parameters */
localparam [3:0] P_PK = 4'd0;
localparam [3:0] P_ASP = 4'd1;
localparam [3:0] P_ERR = 4'd2;
localparam [3:0] P_UP = 4'd3;
localparam [3:0] P_DOWN = 4'd4;
localparam [3:0] P_EXTRA = 4'd5;
localparam [3:0] P_BASE = 4'd6;
localparam [3:0] P_ZS = 4'd7;
localparam [3:0] P_LS = 4'd8;
localparam [3:0] P_STW = 4'd9;
localparam [3:0] P_SF = 4'd10;
localparam [3:0] P_TF = 4'd11;
localparam [3:0] P_SKW = 4'd12;
localparam integer P_COUNT = 13;
/* the end of a package list */
localparam signed [31:0] TERM = -32'sd999999;
/* the package's words: pdest, pz, count, ptex, sfrac, tfrac, light, zi */
localparam [2:0] W_PD = 3'd0, W_PZ = 3'd1, W_CNT = 3'd2, W_PT = 3'd3, W_SF = 3'd4, W_TF = 3'd5, W_LL = 3'd6, W_ZI = 3'd7;
/* the words of a line */
localparam [2:0] LINE_LAST = 3'd7;
/* a package's size */
localparam [24:0] PKG_BYTES = 25'd32;
/* fill destinations */
localparam [1:0] D_PKG = 2'd0, D_SKIN = 2'd1, D_Z = 2'd2;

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

/* ---- the package read ahead ---- */
reg  [31:0] pb [0:7];
reg         pb_full, pf_end, pf_run;
reg  [24:0] pf_addr;
/* the fill engine: busy, its destination, the word */
reg         f_busy;
reg  [1:0]  f_dest;
reg  [2:0]  fw;

/* ---- the control ---- */
localparam [1:0] C_IDLE = 2'd0, C_PKG = 2'd1, C_PIX = 2'd2, C_END = 2'd3;
reg  [1:0]  cs;
reg  signed [31:0] asp, err;
/* the pixel stepper */
reg  [24:0] pd, pz, pt;
reg  signed [31:0] lsf, ltf, ll, lzi;
reg  [31:0] pn;
/* the package taken now: its pixels, the error term's next values */
wire signed [31:0] lcount = asp - $signed(pb[W_CNT]);
wire signed [31:0] err_up = err + $signed(prm[P_UP]);
/* the next pixel's texel address */
wire signed [31:0] lsf_n = lsf + $signed(prm[P_SF]);
wire signed [31:0] ltf_n = ltf + $signed(prm[P_TF]);
wire [24:0] pt_n = pt + prm[P_STW][24:0] + {{9{lsf_n[31]}}, lsf_n[31:16]} + (ltf_n[16] ? prm[P_SKW][24:0] : 25'd0);

/* ---- the pipeline: 1 issue, 2 z and texel read, 3 colormap read ---- */
reg         v1, v2, v3;
reg  [24:0] pz1, pt1, pd1, pz2, pt2, pd2, pz3, pd3;
reg  [15:0] zc1, zc2, zc3;
reg  [5:0]  lr1, lr2;
reg  [13:0] c3;
/* a miss being filled (M_FILL), the clock after it (M_REREAD) */
localparam [1:0] M_RUN = 2'd0, M_FILL = 2'd1, M_REREAD = 2'd2;
reg  [1:0]  ms_st;
/* stage 2: the texel, the z in the buffer, the test, the colormap entry */
wire [7:0]  tex2 = k_q[{pt2[1:0], 3'd0} +: 8];
wire [15:0] zb2 = pz2[1] ? z_q[31:16] : z_q[15:0];
wire        pass2 = ($signed(zc2) >= $signed(zb2));
wire [13:0] c2 = {lr2, tex2};
wire        miss2 = v2 && (!k_hit || !z_hit);
/* the word collectors (pixels, z) and their finished words */
reg         pw_v, po_v, zw_v, zo_v;
reg  [24:2] pw_a, po_a, zw_a, zo_a;
reg  [31:0] pw_d, po_d, zw_d, zo_d;
reg  [3:0]  pw_be, po_be, zw_be, zo_be;
wire        p_new = !pw_v || (pw_a != pd3[24:2]);
wire        z_new = !zw_v || (zw_a != pz3[24:2]);
/* stage 3 cannot leave: its word would replace one whose finished slot is still taken */
wire        stall_w = v3 && ((pw_v && p_new && po_v) || (zw_v && z_new && zo_v));
wire        stall = (ms_st != M_RUN) || miss2 || stall_w;
/* the caches' read addresses (held while stalled), the colormap's */
assign k_ra = stall ? pt2 : pt1;
assign z_ra = stall ? pz2 : pz1;
assign m_ra = stall ? c3[13:2] : c2[13:2];
/* fills into the caches; stage 3's z into the z cache */
wire        z3_write = !stall && v3;
assign k_we    = f_valid && f_busy && (f_dest == D_SKIN);
assign k_waddr = {f_line, fw};
assign k_twe   = k_we && (fw == LINE_LAST);
assign z_we    = (f_valid && f_busy && (f_dest == D_Z)) || z3_write;
assign z_waddr = z3_write ? pz3[24:2] : {f_line, fw};
assign z_be    = z3_write ? (pz3[1] ? 4'b1100 : 4'b0011) : 4'b1111;
assign z_wd    = z3_write ? {zc3, zc3} : f_data;
assign z_twe   = f_valid && f_busy && (f_dest == D_Z) && (fw == LINE_LAST);
/* the pixel of stage 3 */
wire [7:0]  pix3 = m_q[{c3[1:0], 3'd0} +: 8];

always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
        cq_wp   <= {(CQ_BITS+1){1'b0}};
        cq_rp   <= {(CQ_BITS+1){1'b0}};
        cs      <= C_IDLE;
        pb_full <= 1'b0;
        pf_end  <= 1'b0;
        pf_run  <= 1'b0;
        f_busy  <= 1'b0;
        f_req   <= 1'b0;
        f_dest  <= D_PKG;
        fw      <= 3'd0;
        ms_st   <= M_RUN;
        v1      <= 1'b0;
        v2      <= 1'b0;
        v3      <= 1'b0;
        pw_v    <= 1'b0;
        po_v    <= 1'b0;
        zw_v    <= 1'b0;
        zo_v    <= 1'b0;
        w_req   <= 1'b0;
        pn      <= 32'd0;
    end
    else
    begin
/* the FIFO's write pointer */
        if (c_we && !c_full)
        begin
            cq_wp <= cq_wp + 1'b1;
        end

/* ---- the fill engine: a miss first, else the next package ---- */
        f_req <= 1'b0;
        if (!f_busy)
        begin
            if ((ms_st == M_RUN) && miss2 && !stall_w)
            begin
                f_busy <= 1'b1;
                f_req  <= 1'b1;
                f_dest <= !k_hit ? D_SKIN : D_Z;
                f_line <= !k_hit ? pt2[24:5] : pz2[24:5];
                fw     <= 3'd0;
                ms_st  <= M_FILL;
            end
            else if (pf_run && !pf_end && !pb_full && !miss2)
            begin
                f_busy <= 1'b1;
                f_req  <= 1'b1;
                f_dest <= D_PKG;
                f_line <= pf_addr[24:5];
                fw     <= 3'd0;
            end
        end
        else if (f_valid)
        begin
/* a word: into the package buffer (the caches take theirs above) */
            fw <= fw + 3'd1;
            if (f_dest == D_PKG)
            begin
                pb[fw] <= f_data;
                if ((fw == W_CNT) && ($signed(f_data) == TERM))
                begin
                    pf_end <= 1'b1;
                end
            end
            if (fw == LINE_LAST)
            begin
                f_busy <= 1'b0;
                if (f_dest == D_PKG)
                begin
                    pb_full <= 1'b1;
                    pf_addr <= pf_addr + PKG_BYTES;
                end
                else
                begin
                    ms_st <= M_REREAD;
                end
            end
        end
/* one clock for the caches to read the stalled addresses again */
        if (ms_st == M_REREAD)
        begin
            ms_st <= M_RUN;
        end

/* ---- the control ---- */
        case (cs)
/* the next command */
            C_IDLE:
                if (!cq_empty && !k_busy && !z_busy)
                begin
                    cq_rp <= cq_rp + 1'b1;
                    if (cq_head[63:62] == K_PARAM)
                    begin
                        prm[cq_head[35:32]] <= cq_head[31:0];
                    end
                    else if (cq_head[63:62] == K_GO)
                    begin
                        asp     <= prm[P_ASP];
                        err     <= prm[P_ERR];
                        pf_addr <= prm[P_PK][24:0];
                        pf_run  <= 1'b1;
                        pf_end  <= 1'b0;
                        pb_full <= 1'b0;
                        cs      <= C_PKG;
                    end
                end
/* a package: the end, or its pixels (none: the next package) */
            C_PKG:
                if (pb_full)
                begin
                    pb_full <= 1'b0;
                    if ($signed(pb[W_CNT]) == TERM)
                    begin
                        pf_run <= 1'b0;
                        cs     <= C_END;
                    end
                    else
                    begin
/* the error term */
                        if (err_up >= 0)
                        begin
                            asp <= asp + $signed(prm[P_EXTRA]);
                            err <= err_up - $signed(prm[P_DOWN]);
                        end
                        else
                        begin
                            asp <= asp + $signed(prm[P_BASE]);
                            err <= err_up;
                        end
                        if (lcount != 0)
                        begin
                            pd  <= pb[W_PD][24:0];
                            pz  <= pb[W_PZ][24:0];
                            pt  <= pb[W_PT][24:0];
                            lsf <= pb[W_SF];
                            ltf <= pb[W_TF];
                            ll  <= pb[W_LL];
                            lzi <= pb[W_ZI];
                            pn  <= lcount;
                            cs  <= C_PIX;
                        end
                    end
                end
/* the pixels, one per clock */
            C_PIX:
                if (!stall)
                begin
                    pd  <= pd + 25'd1;
                    pz  <= pz + 25'd2;
                    pt  <= pt_n;
                    lsf <= {16'd0, lsf_n[15:0]};
                    ltf <= {16'd0, ltf_n[15:0]};
                    ll  <= ll + $signed(prm[P_LS]);
                    lzi <= lzi + $signed(prm[P_ZS]);
                    pn  <= pn - 32'd1;
                    if (pn == 32'd1)
                    begin
                        cs <= C_PKG;
                    end
                end
/* the list done: the pipeline empty, the last words written */
            default:
                if (!v1 && !v2 && !v3 && !pw_v && !po_v && !zw_v && !zo_v && !w_req && !f_busy && (ms_st == M_RUN))
                begin
                    cs <= C_IDLE;
                end
        endcase

/* ---- the pipeline ---- */
        if (!stall)
        begin
/* stage 3 out (the test passed): the pixel and the z into their words */
            if (v3)
            begin
                if (p_new)
                begin
                    if (pw_v)
                    begin
                        po_v  <= 1'b1;
                        po_a  <= pw_a;
                        po_d  <= pw_d;
                        po_be <= pw_be;
                    end
                    pw_be <= 4'b0001 << pd3[1:0];
                end
                else
                begin
                    pw_be <= pw_be | (4'b0001 << pd3[1:0]);
                end
                pw_v <= 1'b1;
                pw_a <= pd3[24:2];
                pw_d[{pd3[1:0], 3'd0} +: 8] <= pix3;
                if (z_new)
                begin
                    if (zw_v)
                    begin
                        zo_v  <= 1'b1;
                        zo_a  <= zw_a;
                        zo_d  <= zw_d;
                        zo_be <= zw_be;
                    end
                    zw_be <= pz3[1] ? 4'b1100 : 4'b0011;
                end
                else
                begin
                    zw_be <= zw_be | (pz3[1] ? 4'b1100 : 4'b0011);
                end
                zw_v <= 1'b1;
                zw_a <= pz3[24:2];
                zw_d[{pz3[1], 4'd0} +: 16] <= zc3;
            end
            else if ((cs == C_END) && !v1 && !v2)
            begin
/* the list done: the words being collected go to their finished slots */
                if (pw_v && !po_v)
                begin
                    po_v  <= 1'b1;
                    po_a  <= pw_a;
                    po_d  <= pw_d;
                    po_be <= pw_be;
                    pw_v  <= 1'b0;
                end
                if (zw_v && !zo_v)
                begin
                    zo_v  <= 1'b1;
                    zo_a  <= zw_a;
                    zo_d  <= zw_d;
                    zo_be <= zw_be;
                    zw_v  <= 1'b0;
                end
            end
/* stage 2 -> 3: only pixels that pass the z test go on */
            v3  <= v2 && pass2;
            pz3 <= pz2;
            pd3 <= pd2;
            zc3 <= zc2;
            c3  <= c2;
            v2  <= v1;
            pz2 <= pz1;
            pt2 <= pt1;
            pd2 <= pd1;
            zc2 <= zc1;
            lr2 <= lr1;
/* stage 1: the next pixel */
            v1  <= (cs == C_PIX);
            pz1 <= pz;
            pt1 <= pt;
            pd1 <= pd;
            zc1 <= lzi[31:16];
            lr1 <= ll[13:8];
        end

/* ---- the write port: a finished word out (pixels first) ---- */
        if (!w_req || w_ready)
        begin
            w_req <= 1'b0;
            if (po_v)
            begin
                w_req  <= 1'b1;
                w_addr <= po_a;
                w_data <= po_d;
                w_be   <= po_be;
                po_v   <= 1'b0;
            end
            else if (zo_v)
            begin
                w_req  <= 1'b1;
                w_addr <= zo_a;
                w_data <= zo_d;
                w_be   <= zo_be;
                zo_v   <= 1'b0;
            end
        end
    end

/* idle: nothing queued, drawn or unwritten */
assign busy = !cq_empty || (cs != C_IDLE) || v1 || v2 || v3 || pw_v || po_v || zw_v || zo_v || w_req || f_busy;

endmodule

`default_nettype wire
