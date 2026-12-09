/* lq_span -- LQuake: Quake II's textured world span drawer (ref_soft D_DrawSpans16) in hardware */
/* */
/* Commands come through a FIFO in the CPU's order: */
/* parameter writes  {2'b01, index, value}: the surface's gradients, steps, clamps and places (P_*), once per */
/*                   surface */
/* spans             {2'b10, count, v, u}: draw a span with the parameters written before it */
/* Per span: its start's s / z, t / z, 1 / z = origin + v * d/dv + u * d/du (as the software computes them); */
/* z = 65536 / zi, s = sdivz * z + sadjust, t = tdivz * z + tadjust (clamped); then segments of */
/* 8 pixels: the next s, t at the segment's end as id's code computes them (the last segment ends on the */
/* span's last pixel, its steps divided by its length - 1), the pixels in between stepped in 16.16. */
/* Floats: single precision without denormals, results truncated (not rounded): the texture coordinate */
/* can differ from the software's in its last bit, which moves a texel only at a boundary. */
/* The reciprocal: a table of 1 / mantissa (2^RT_BITS entries) and one Newton step. */
/* The next segment is computed while the current one is drawn (a two-entry segment queue). */
/* Pixels: texel address = cacheblock + (s >> 16) + (t >> 16) * cachewidth, through an 8 KB direct-mapped */
/* cache of 32-byte lines (lq_cache, outside; fills from the memory port), written as bytes to the frame (pixel port). */
`default_nettype none

module lq_span #(
/* the command FIFO's depth (log 2) */
    parameter integer CQ_BITS = 6,
/* the reciprocal table's entries (log 2) */
    parameter integer RT_BITS = 9
) (
    input  wire        clk,
    input  wire        rst_n,
/* commands */
    input  wire        c_we,
    input  wire [63:0] c_data,
    output wire        c_full,
    output wire        busy,
/* cache line fill: request a 32-byte line, then 8 words arrive (f_valid) */
    output reg         f_req,
    output reg  [24:5] f_line,
    input  wire        f_valid,
    input  wire [31:0] f_data,
/* the texel cache (lq_cache, through lq_accel): read address, word, hit; line writes; flush */
    output wire [24:0] k_ra,
    input  wire [31:0] k_q,
    input  wire        k_hit,
    output wire        k_we,
    output wire [24:2] k_waddr,
    output wire        k_twe,
    output wire        k_flush,
    input  wire        k_busy,
/* pixel writes (held until p_ready) */
    output reg         p_req,
    output reg  [24:0] p_addr,
    output reg  [7:0]  p_data,
    input  wire        p_ready
);

/* command kinds */
localparam [1:0] K_PARAM = 2'b01;
localparam [1:0] K_SPAN = 2'b10;
/* parameters (0 .. 2 not used) */
localparam [4:0] P_S8 = 5'd3;
localparam [4:0] P_T8 = 5'd4;
localparam [4:0] P_Z8 = 5'd5;
localparam [4:0] P_SU = 5'd6;
localparam [4:0] P_TU = 5'd7;
localparam [4:0] P_ZU = 5'd8;
localparam [4:0] P_SADJ = 5'd9;
localparam [4:0] P_TADJ = 5'd10;
localparam [4:0] P_BBS = 5'd11;
localparam [4:0] P_BBT = 5'd12;
localparam [4:0] P_CB = 5'd13;
localparam [4:0] P_CW = 5'd14;
localparam [4:0] P_VB = 5'd15;
localparam [4:0] P_SW = 5'd16;
/* the surface's gradients' origins and v steps (the u steps are P_SU .. P_ZU) */
localparam [4:0] P_SO = 5'd17;
localparam [4:0] P_TO = 5'd18;
localparam [4:0] P_ZO = 5'd19;
localparam [4:0] P_SV = 5'd20;
localparam [4:0] P_TV = 5'd21;
localparam [4:0] P_ZV = 5'd22;
localparam integer P_COUNT = 23;
/* a segment's pixels; the lower clamp of a segment's end */
localparam [9:0] SEG = 10'd8;
localparam signed [31:0] END_MIN = 32'sd8;
/* single precision: the exponent's bias; the exponent of 65536 / zi */
localparam [7:0] BIAS = 8'd127;
localparam [8:0] RECIP_EXP = 9'd269;
/* 2.0 in 1.23 fixed point (the Newton step's 2 - m * r0) */
localparam [24:0] TWO_23 = 25'h1000000;
/* the cache: lines (log 2), words per line */
localparam integer LINE_BITS = 8;
localparam [2:0] LINE_LAST = 3'd7;

/* ---- floating point (single precision, no denormals, truncating) ---- */
/* a * b */
function [31:0] fmul(input [31:0] a, input [31:0] b);
    reg [47:0] p;
    reg [9:0]  e;
    begin
        p = {1'b1, a[22:0]} * {1'b1, b[22:0]};
        e = {2'b00, a[30:23]} + {2'b00, b[30:23]} - {2'b00, BIAS} + {9'd0, p[47]};
/* a zero operand, or an underflow: 0 */
        if ((a[30:23] == 8'd0) || (b[30:23] == 8'd0) || e[9])
        begin
            fmul = 32'd0;
        end
        else
        begin
            fmul = {a[31] ^ b[31], e[7:0], p[47] ? p[46:24] : p[45:23]};
        end
    end
endfunction
/* a + b */
function [31:0] fadd(input [31:0] a, input [31:0] b);
    reg [31:0] x, y;
    reg [7:0]  d;
    reg [25:0] mx, my, m;
    reg [7:0]  e;
    integer    k;
    reg [4:0]  lz;
    reg        found;
    begin
/* x: the larger magnitude */
        if (a[30:0] >= b[30:0])
        begin
            x = a;
            y = b;
        end
        else
        begin
            x = b;
            y = a;
        end
        d  = x[30:23] - y[30:23];
        mx = {2'b01, x[22:0], 1'b0};
        my = (y[30:23] == 8'd0) ? 26'd0 : ((d > 8'd25) ? 26'd0 : ({2'b01, y[22:0], 1'b0} >> d));
        m  = (x[31] == y[31]) ? (mx + my) : (mx - my);
        e  = x[30:23];
/* normalise: a carry, or leading zeros */
        lz    = 5'd0;
        found = 1'b0;
        for (k = 24; k >= 0; k = k - 1)
        begin
            if ((m[k] == 1'b1) && !found)
            begin
                lz    = 5'd24 - k[4:0];
                found = 1'b1;
            end
        end
        if (x[30:23] == 8'd0)
        begin
            fadd = y;
        end
        else if (m == 26'd0)
        begin
            fadd = 32'd0;
        end
        else if (m[25])
        begin
            fadd = {x[31], e + 8'd1, m[24:2]};
        end
        else if ({1'b0, e} <= {4'd0, lz})
        begin
            fadd = 32'd0;
        end
        else
        begin
            m    = m << lz;
            fadd = {x[31], e - {3'd0, lz}, m[23:1]};
        end
    end
endfunction
/* (int) a, toward zero */
function signed [31:0] f2i(input [31:0] a);
    reg [8:0]  sh;
    reg [54:0] v;
    begin
        sh = {1'b0, a[30:23]} - {1'b0, BIAS};
/* below 1: 0; up to 2^31 */
        if (a[30:23] < BIAS)
        begin
            f2i = 32'sd0;
        end
        else
        begin
            v   = {31'd0, 1'b1, a[22:0]} << sh[4:0];
            f2i = a[31] ? -$signed(v[54:23]) : $signed(v[54:23]);
        end
    end
endfunction
/* a small integer 0..7 as a float */
function [31:0] i2f3(input [2:0] n);
    begin
        case (n)
            3'd1: i2f3 = 32'h3F80_0000;
            3'd2: i2f3 = 32'h4000_0000;
            3'd3: i2f3 = 32'h4040_0000;
            3'd4: i2f3 = 32'h4080_0000;
            3'd5: i2f3 = 32'h40A0_0000;
            3'd6: i2f3 = 32'h40C0_0000;
            3'd7: i2f3 = 32'h40E0_0000;
            default: i2f3 = 32'd0;
        endcase
    end
endfunction
/* 2^32 / k, rounded up (k = 1..7): x / k = (x * this) >> 32 for |x| < 2^28 */
function [31:0] inv3(input [2:0] k);
    begin
        case (k)
            3'd2: inv3 = 32'h8000_0000;
            3'd3: inv3 = 32'h5555_5556;
            3'd4: inv3 = 32'h4000_0000;
            3'd5: inv3 = 32'h3333_3334;
            3'd6: inv3 = 32'h2AAA_AAAB;
            3'd7: inv3 = 32'h2492_4925;
            default: inv3 = 32'hFFFF_FFFF;
        endcase
    end
endfunction
/* x / k toward zero (k = 1..7) */
function signed [31:0] divk(input signed [31:0] x, input [2:0] k);
    reg [31:0] ax;
    reg [63:0] q;
    begin
        ax = x[31] ? -x : x;
        q  = (k == 3'd1) ? {ax, 32'd0} : (ax * inv3(k));
        divk = x[31] ? -$signed(q[63:32]) : $signed(q[63:32]);
    end
endfunction

/* the reciprocal table: entry i = 2^18 / (1 + (i + 0.5) / 2^RT_BITS), 18 bits (0.5 .. 1 scaled) */
reg [17:0] rtab [0:(1<<RT_BITS)-1];
integer ri;
initial
begin
    for (ri = 0; ri < (1 << RT_BITS); ri = ri + 1)
    begin
        rtab[ri] = (64'd1 << 38) / (64'd1048576 + (ri * (64'd1 << (20 - RT_BITS))) + (64'd1 << (19 - RT_BITS)));
    end
end

/* ---- the command FIFO ---- */
reg  [63:0] cq [0:(1<<CQ_BITS)-1];
reg  [CQ_BITS:0] cq_wp, cq_rp;
wire        cq_empty = (cq_wp == cq_rp);
wire [CQ_BITS:0] cq_used = cq_wp - cq_rp;
assign c_full = cq_used[CQ_BITS];
wire [63:0] cq_head = cq[cq_rp[CQ_BITS-1:0]];
always @(posedge clk)
/* written */
    if (c_we && !c_full)
    begin
        cq[cq_wp[CQ_BITS-1:0]] <= c_data;
    end

/* ---- parameters ---- */
reg  [31:0] prm [0:P_COUNT-1];

/* ---- the segment calculator: one shared 24 x 24 multiplier (registered), a two-stage adder ---- */
/* the states: a span's prologue (P*), then rounds of TAB .. PUSH, one per segment end (round 0 = the start) */
localparam [5:0] S_IDLE = 6'd0, S_P1 = 6'd1, S_P2 = 6'd2, S_P3 = 6'd3, S_TAB = 6'd4, S_M1 = 6'd5, S_W1 = 6'd6,
                 S_M2 = 6'd7, S_W2 = 6'd8, S_ZM = 6'd9, S_MT = 6'd10, S_FS = 6'd11, S_FT = 6'd12, S_IT = 6'd13,
                 S_PUSH = 6'd14, S_D1 = 6'd15, S_D2 = 6'd16, S_D3 = 6'd17, S_PL = 6'd18,
                 S_G1 = 6'd19, S_G2 = 6'd20, S_G3 = 6'd21, S_G4 = 6'd22, S_G5 = 6'd23, S_G6 = 6'd24, S_G7 = 6'd25,
                 S_G8 = 6'd26, S_G9 = 6'd27, S_G10 = 6'd28, S_G11 = 6'd29, S_G12 = 6'd30, S_G13 = 6'd31;
reg  [5:0]  cs;
/* the span's start (u, v) as floats; the gradients' products dv * d/dv and du * d/du */
reg  [31:0] fu, fv, pv_s, pv_t, pv_z, pu_s, pu_t, pu_z;
reg  [31:0] sdivz, tdivz, zi, z, sdivz_n, tdivz_n, zi_n, mls, mlt, mlz;
reg  signed [31:0] s, t, sn, tn, si, ti, ss, ts;
reg  [9:0]  left, scount, scount_n, sp_v, sp_u;
reg  [2:0]  lastk;
reg  [24:0] pdest;
reg         first, seg_last, seg_last_n, nl;
reg  [17:0] r0;
reg  [8:0]  ze;
/* the last segment's (count - 1) as a float */
wire [31:0] kf = i2f3(lastk);
/* the next segment: its length, the pixels after it */
wire [9:0]  cnt_next = (left >= SEG) ? SEG : left;
wire [9:0]  left_after = left - cnt_next;
/* the multiplier (registered) */
reg  [23:0] mx, my;
reg  [47:0] mp;
always @(posedge clk) mp <= mx * my;
/* a float product: mantissa product, the operands' signs and exponents */
function [31:0] fprod(input [47:0] p, input [31:0] a, input [31:0] b);
    reg [9:0] e;
    begin
        e = {2'b00, a[30:23]} + {2'b00, b[30:23]} - {2'b00, BIAS} + {9'd0, p[47]};
        fprod = ((a[30:23] == 8'd0) || (b[30:23] == 8'd0) || e[9] || (e == 10'd0)) ? 32'd0 : {a[31] ^ b[31], e[7:0], p[47] ? p[46:24] : p[45:23]};
    end
endfunction
/* (int) of a product straight from the multiplier: p * 2^-k (k = 300 - both exponents), toward zero; */
/* the same as truncating to a float first while the result stays below 2^24 */
function signed [31:0] p2i(input [47:0] p, input [9:0] k, input sg, input zero);
    reg [47:0] v;
    begin
        v   = (k > 10'd47) ? 48'd0 : (p >> k[5:0]);
        p2i = zero ? 32'sd0 : (sg ? -$signed(v[31:0]) : $signed(v[31:0]));
    end
endfunction
/* the shift of a product of two floats with these exponents */
localparam [9:0] P2I_BASE = 10'd300;
reg  [9:0]  k_p;
/* z = 2^41 / m (in mp) as a float */
wire [31:0] z_now = mp[41] ? {1'b0, ze[7:0] + 8'd1, mp[40:18]} : {1'b0, ze[7:0], mp[39:17]};
/* the adder: stage 1 aligns, stage 2 adds and normalises */
reg  [31:0] fa_x, fa_y;
reg         a1_same, a1_xz, a1_yz;
reg  [31:0] a1_x, a1_y;
reg  [25:0] a1_mx, a1_my;
reg  [31:0] fa_r;
always @(posedge clk)
begin
/* the larger magnitude first; the smaller shifted to its exponent */
    if (fa_x[30:0] >= fa_y[30:0])
    begin
        a1_x  <= fa_x;
        a1_y  <= fa_y;
        a1_my <= (fa_y[30:23] == 8'd0) ? 26'd0 : (((fa_x[30:23] - fa_y[30:23]) > 8'd25) ? 26'd0 : ({2'b01, fa_y[22:0], 1'b0} >> (fa_x[30:23] - fa_y[30:23])));
        a1_mx <= {2'b01, fa_x[22:0], 1'b0};
    end
    else
    begin
        a1_x  <= fa_y;
        a1_y  <= fa_x;
        a1_my <= (fa_x[30:23] == 8'd0) ? 26'd0 : (((fa_y[30:23] - fa_x[30:23]) > 8'd25) ? 26'd0 : ({2'b01, fa_x[22:0], 1'b0} >> (fa_y[30:23] - fa_x[30:23])));
        a1_mx <= {2'b01, fa_y[22:0], 1'b0};
    end
    a1_same <= (fa_x[31] == fa_y[31]);
    fa_r    <= add2(a1_x, a1_y, a1_mx, a1_my, a1_same);
end
function [31:0] add2(input [31:0] x, input [31:0] y, input [25:0] mx2, input [25:0] my2, input same);
    reg [25:0] m;
    reg [4:0]  lz;
    reg        found;
    integer    k;
    begin
        m     = same ? (mx2 + my2) : (mx2 - my2);
        lz    = 5'd0;
        found = 1'b0;
        for (k = 24; k >= 0; k = k - 1)
        begin
            if ((m[k] == 1'b1) && !found)
            begin
                lz    = 5'd24 - k[4:0];
                found = 1'b1;
            end
        end
        if (x[30:23] == 8'd0)
        begin
            add2 = y;
        end
        else if (m == 26'd0)
        begin
            add2 = 32'd0;
        end
        else if (m[25])
        begin
            add2 = {x[31], x[30:23] + 8'd1, m[24:2]};
        end
        else if ({1'b0, x[30:23]} <= {4'd0, lz})
        begin
            add2 = 32'd0;
        end
        else
        begin
            m    = m << lz;
            add2 = {x[31], x[30:23] - {3'd0, lz}, m[23:1]};
        end
    end
endfunction
/* the last segment's division by (count - 1): |x| * ceil(2^28 / k) >> 28, exact for |x| < 2^25 */
function [27:0] inv28(input [2:0] k);
    begin
        case (k)
            3'd2: inv28 = 28'h8000000;
            3'd3: inv28 = 28'h5555556;
            3'd4: inv28 = 28'h4000000;
            3'd5: inv28 = 28'h3333334;
            3'd6: inv28 = 28'h2AAAAAB;
            3'd7: inv28 = 28'h2492493;
            default: inv28 = 28'hFFFFFFF;
        endcase
    end
endfunction
reg  [24:0] dx;
reg         dneg;
reg  [52:0] dq;
always @(posedge clk) dq <= dx * inv28(scount[2:0] - 3'd1);
/* the segment queue: two entries */
reg  [24:0] q_pd [0:1];
reg  [9:0]  q_n [0:1];
reg  signed [31:0] q_s [0:1], q_t [0:1], q_ss [0:1], q_ts [0:1];
reg  [1:0]  q_wp, q_rp;
wire [1:0]  q_used = q_wp - q_rp;
wire        q_full = q_used[1];
wire        q_empty = (q_wp == q_rp);
/* a 10-bit integer as a float (exact) */
function [31:0] i2f10(input [9:0] n);
    integer   b;
    reg [3:0] top;
    reg [22:0] m;
    begin
        top = 4'd0;
        for (b = 0; b < 10; b = b + 1)
        begin
            if (n[b])
            begin
                top = b[3:0];
            end
        end
        m = {n, 13'd0} << (5'd10 - {1'b0, top});
        i2f10 = (n == 10'd0) ? 32'd0 : {1'b0, BIAS + {4'd0, top}, m[22:0]};
    end
endfunction
/* clamp a coordinate */
function signed [31:0] clampv(input signed [31:0] v, input signed [31:0] lo, input signed [31:0] hi);
    begin
        clampv = (v > hi) ? hi : ((v < lo) ? lo : v);
    end
endfunction
/* a float's mantissa with its hidden one */
function [23:0] man(input [31:0] f);
    begin
        man = {1'b1, f[22:0]};
    end
endfunction

always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
        cs    <= S_IDLE;
        cq_wp <= {(CQ_BITS+1){1'b0}};
        cq_rp <= {(CQ_BITS+1){1'b0}};
        q_wp  <= 2'd0;
        left  <= 10'd0;
        first <= 1'b0;
    end
    else
    begin
/* the FIFO's write pointer */
        if (c_we && !c_full)
        begin
            cq_wp <= cq_wp + 1'b1;
        end
        case (cs)
/* the next command: a parameter, or a span */
            S_IDLE:
                if (!cq_empty && !k_busy)
                begin
                    cq_rp <= cq_rp + 1'b1;
                    if (cq_head[63:62] == K_PARAM)
                    begin
                        prm[cq_head[36:32]] <= cq_head[31:0];
                    end
                    else if (cq_head[63:62] == K_SPAN)
                    begin
                        fu    <= i2f10(cq_head[9:0]);
                        fv    <= i2f10(cq_head[19:10]);
                        left  <= cq_head[29:20];
                        lastk <= cq_head[22:20] - 3'd1;
                        sp_v  <= cq_head[19:10];
                        sp_u  <= cq_head[9:0];
                        first <= 1'b1;
                        cs    <= S_G1;
                    end
                end
/* the span's start values as the software computes them: origin + v * d/dv + u * d/du (products two clocks */
/* after the multiplier gets them, sums three clocks after the adder) */
            S_G1:
            begin
                mx <= man(fv);
                my <= man(prm[P_SV]);
                cs <= S_G2;
            end
            S_G2:
            begin
                my <= man(prm[P_TV]);
                cs <= S_G3;
            end
            S_G3:
            begin
                my   <= man(prm[P_ZV]);
                pv_s <= fprod(mp, fv, prm[P_SV]);
                cs   <= S_G4;
            end
            S_G4:
            begin
                mx   <= man(fu);
                my   <= man(prm[P_SU]);
                pv_t <= fprod(mp, fv, prm[P_TV]);
                cs   <= S_G5;
            end
            S_G5:
            begin
                my   <= man(prm[P_TU]);
                pv_z <= fprod(mp, fv, prm[P_ZV]);
                fa_x <= prm[P_SO];
                fa_y <= pv_s;
                cs   <= S_G6;
            end
            S_G6:
            begin
                my   <= man(prm[P_ZU]);
                pu_s <= fprod(mp, fu, prm[P_SU]);
                fa_x <= prm[P_TO];
                fa_y <= pv_t;
                cs   <= S_G7;
            end
            S_G7:
            begin
                pu_t <= fprod(mp, fu, prm[P_TU]);
                fa_x <= prm[P_ZO];
                fa_y <= pv_z;
                cs   <= S_G8;
            end
            S_G8:
            begin
                pu_z <= fprod(mp, fu, prm[P_ZU]);
                fa_x <= fa_r;
                fa_y <= pu_s;
                cs   <= S_G9;
            end
            S_G9:
            begin
                fa_x <= fa_r;
                fa_y <= pu_t;
                cs   <= S_G10;
            end
            S_G10:
            begin
                fa_x <= fa_r;
                fa_y <= pu_z;
                cs   <= S_G11;
            end
            S_G11:
            begin
                sdivz <= fa_r;
                cs    <= S_G12;
            end
            S_G12:
            begin
                tdivz <= fa_r;
                cs    <= S_G13;
            end
            S_G13:
            begin
                zi <= fa_r;
                cs <= S_P1;
            end
/* the prologue: the last segment's steps (count - 1) * d/du; the first pixel's address */
            S_P1:
            begin
                mx    <= man(prm[P_SU]);
                my    <= man(kf);
                pdest <= prm[P_VB][24:0] + (prm[P_SW][9:0] * sp_v) + {15'd0, sp_u};
                cs    <= S_P2;
            end
            S_P2:
            begin
                mx <= man(prm[P_TU]);
                cs <= S_P3;
            end
            S_P3:
            begin
                mx  <= man(prm[P_ZU]);
                mls <= fprod(mp, prm[P_SU], kf);
                cs  <= S_TAB;
            end
/* a round: the table's 1 / zi; the next segment's length; sdivz + its step into the adder */
            S_TAB:
            begin
                r0         <= rtab[zi[22:23-RT_BITS]];
                ze         <= RECIP_EXP - {1'b0, zi[30:23]};
                scount_n   <= cnt_next;
                seg_last_n <= (left_after == 10'd0);
                left       <= left_after;
                nl         <= (left_after != 10'd0);
                if (first)
                begin
                    mlt <= fprod(mp, prm[P_TU], kf);
                end
                fa_x <= sdivz;
                fa_y <= (left_after != 10'd0) ? prm[P_S8] : mls;
                cs   <= S_M1;
            end
/* m * r0; tdivz + its step */
            S_M1:
            begin
                mx <= man(zi);
                my <= {6'd0, r0};
                if (first)
                begin
                    mlz <= fprod(mp, prm[P_ZU], kf);
                end
                fa_x <= tdivz;
                fa_y <= nl ? prm[P_T8] : mlt;
                cs   <= S_W1;
            end
/* zi + its step */
            S_W1:
            begin
                fa_x <= zi;
                fa_y <= nl ? prm[P_Z8] : mlz;
                cs   <= S_M2;
            end
/* r0 * (2 - m * r0); the sums come out */
            S_M2:
            begin
                mx      <= TWO_23 - {1'b0, mp[41:18]};
                my      <= {6'd0, r0};
                sdivz_n <= fa_r;
                cs      <= S_W2;
            end
            S_W2:
            begin
                tdivz_n <= fa_r;
                cs      <= S_ZM;
            end
/* z; sdivz * z, tdivz * z */
            S_ZM:
            begin
                z    <= z_now;
                mx   <= man(sdivz);
                my   <= man(z_now);
                zi_n <= fa_r;
                cs   <= S_MT;
            end
            S_MT:
            begin
                mx  <= man(tdivz);
                k_p <= P2I_BASE - {2'b00, sdivz[30:23]} - {2'b00, z[30:23]};
                cs  <= S_FS;
            end
            S_FS:
            begin
                si  <= p2i(mp, k_p, sdivz[31], sdivz[30:23] == 8'd0);
                k_p <= P2I_BASE - {2'b00, tdivz[30:23]} - {2'b00, z[30:23]};
                cs  <= S_FT;
            end
            S_FT:
            begin
                ti <= p2i(mp, k_p, tdivz[31], tdivz[30:23] == 8'd0);
                sn <= clampv(si + $signed(prm[P_SADJ]), first ? 32'sd0 : END_MIN, $signed(prm[P_BBS]));
                cs <= S_IT;
            end
            S_IT:
            begin
                tn <= clampv(ti + $signed(prm[P_TADJ]), first ? 32'sd0 : END_MIN, $signed(prm[P_BBT]));
                cs <= S_PUSH;
            end
/* the segment out (8 steps: >> 3), or the last one's division; the next round */
            S_PUSH:
                if (!first && seg_last)
                begin
                    dx   <= ((sn - s) < 0) ? (s - sn) : (sn - s);
                    dneg <= ((sn - s) < 0);
                    ss   <= 32'sd0;
                    ts   <= 32'sd0;
                    cs   <= (scount > 10'd1) ? S_D1 : S_PL;
                end
                else if (first || !q_full)
                begin
                    if (!first)
                    begin
                        q_pd[q_wp[0]] <= pdest;
                        q_n[q_wp[0]]  <= scount;
                        q_s[q_wp[0]]  <= s;
                        q_t[q_wp[0]]  <= t;
                        q_ss[q_wp[0]] <= (sn - s) >>> 3;
                        q_ts[q_wp[0]] <= (tn - t) >>> 3;
                        q_wp  <= q_wp + 2'd1;
                        pdest <= pdest + {15'd0, scount};
                    end
                    first    <= 1'b0;
                    s        <= sn;
                    t        <= tn;
                    sdivz    <= sdivz_n;
                    tdivz    <= tdivz_n;
                    zi       <= zi_n;
                    scount   <= scount_n;
                    seg_last <= seg_last_n;
                    cs       <= (scount_n == 10'd0) ? S_IDLE : S_TAB;
                end
            S_D1:
            begin
                dx <= ((tn - t) < 0) ? (t - tn) : (tn - t);
                cs <= S_D2;
            end
            S_D2:
            begin
                ss   <= dneg ? -$signed({7'd0, dq[52:28]}) : $signed({7'd0, dq[52:28]});
                dneg <= ((tn - t) < 0);
                cs   <= S_D3;
            end
            S_D3:
            begin
                ts <= dneg ? -$signed({7'd0, dq[52:28]}) : $signed({7'd0, dq[52:28]});
                cs <= S_PL;
            end
/* the span's last segment */
            S_PL:
                if (!q_full)
                begin
                    q_pd[q_wp[0]] <= pdest;
                    q_n[q_wp[0]]  <= scount;
                    q_s[q_wp[0]]  <= s;
                    q_t[q_wp[0]]  <= t;
                    q_ss[q_wp[0]] <= ss;
                    q_ts[q_wp[0]] <= ts;
                    q_wp <= q_wp + 2'd1;
                    cs   <= S_IDLE;
                end
            default: cs <= S_IDLE;
        endcase
    end

/* ---- the pixel engine: address, cache read, check / write ---- */
/* stage 1: a pixel's texel address and its destination; stage 2: the same after the RAM read */
reg         v1, v2;
reg  [24:0] a1, a2, d1, d2;
reg  signed [31:0] ps, pt, pss, pts;
reg  [24:0] pd;
reg  [9:0]  pn;
reg         pact;
/* a miss: fill state */
localparam [1:0] M_RUN = 2'd0, M_FILL = 2'd1, M_REREAD = 2'd2;
reg  [1:0]  ms_st;
reg  [2:0]  fw;
wire        hit = v2 && k_hit;
wire [31:0] rq = k_q;
wire        stall = (ms_st != M_RUN) || (v2 && !hit) || (p_req && !p_ready);
/* the cache reads every clock (the held address while stalled) */
assign k_ra = stall ? a2 : a1;
/* a line arriving: its words, the line marked after the last */
assign k_we    = f_valid && (ms_st == M_FILL);
assign k_waddr = {a2[24:5], fw};
assign k_twe   = k_we && (fw == LINE_LAST);
/* a new surface (its cache block): the texel cache is emptied (the surface cache is reused) */
assign k_flush = (cs == S_IDLE) && !cq_empty && !k_busy && (cq_head[63:62] == K_PARAM) && (cq_head[36:32] == P_CB);

always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
        q_rp  <= 2'd0;
        pact  <= 1'b0;
        v1    <= 1'b0;
        v2    <= 1'b0;
        p_req <= 1'b0;
        f_req <= 1'b0;
        ms_st <= M_RUN;
        fw    <= 3'd0;
    end
    else
    begin
/* a pixel accepted */
        if (p_req && p_ready)
        begin
            p_req <= 1'b0;
        end
/* a miss: the line from memory */
        case (ms_st)
            M_RUN:
                if (v2 && !hit && !(p_req && !p_ready))
                begin
                    f_req  <= 1'b1;
                    f_line <= a2[24:5];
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
                        ms_st <= M_REREAD;
                    end
                end
            end
/* one clock for the RAM to read the stalled address again */
            default: ms_st <= M_RUN;
        endcase
        if (!stall)
        begin
/* stage 2 done: its pixel out */
            if (v2)
            begin
                p_req  <= 1'b1;
                p_addr <= d2;
                p_data <= rq[{a2[1:0], 3'd0} +: 8];
            end
            v2 <= v1;
            a2 <= a1;
            d2 <= d1;
/* stage 1: the next pixel of the segment */
            v1 <= 1'b0;
            if (pact)
            begin
                v1  <= 1'b1;
                a1  <= prm[P_CB][24:0] + {9'd0, ps[31:16]} + (pt[31:16] * prm[P_CW][15:0]);
                d1  <= pd;
                ps  <= ps + pss;
                pt  <= pt + pts;
                pd  <= pd + 25'd1;
                pn  <= pn - 10'd1;
                if (pn == 10'd1)
                begin
                    pact <= 1'b0;
                end
            end
            else if (!q_empty)
            begin
/* a segment from the queue */
                pact <= 1'b1;
                ps   <= q_s[q_rp[0]];
                pt   <= q_t[q_rp[0]];
                pss  <= q_ss[q_rp[0]];
                pts  <= q_ts[q_rp[0]];
                pd   <= q_pd[q_rp[0]];
                pn   <= q_n[q_rp[0]];
                q_rp <= q_rp + 2'd1;
            end
        end
    end

/* idle: nothing queued, computed or drawn */
assign busy = !cq_empty || (cs != S_IDLE) || !q_empty || pact || v1 || v2 || p_req || (ms_st != M_RUN);

endmodule

`default_nettype wire
