/* lq_accel -- LQuake: Quake II's drawing units behind one command FIFO, their shared memories, one memory port */
/* */
/* The CPU pushes 64-bit commands (lq_soc: two register writes); bits 61:60 pick the unit, the rest is that */
/* unit's command: 0 = lq_span (world spans), 1 = lq_blocks (surface cache), 2 = lq_poly (model spans), */
/* 3 = lq_zspan (z spans). A command waits until the other units are idle, except that spans and z spans */
/* draw at the same time (they share no memory). */
/* Shared memories, each used by one unit at a time: the 8 KB cache (span texels / model skins), the 4 KB */
/* cache (block texels / the z buffer for models), the 16 KB colormap (loaded by lq_blocks, read by lq_blocks */
/* and lq_poly). A cache is flushed when another unit takes it; the z cache also before a model command when */
/* any other command ran since the last one (the z buffer may have changed), or on lq_poly's flush command. */
/* Memory (lq_bus): line reads (cache fills, packages, lightmap words) one at a time; writes (words with byte */
/* enables) into lq_bus's FIFO, one per clock; the span unit's pixel bytes are collected into words first. */
`default_nettype none

module lq_accel (
    input  wire        clk,
    input  wire        rst_n,
/* commands from the CPU */
    input  wire        c_we,
    input  wire [63:0] c_data,
    output wire        c_full,
    output wire        busy,
/* lq_bus's port: line reads */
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

/* the shared FIFO's depth (log 2: 256 commands, the two block RAMs' full depth); the units' own FIFOs (log 2) */
localparam integer CQ_BITS = 8;
localparam integer UQ_BITS = 1;
/* the units */
localparam [1:0] U_SPAN = 2'd0, U_BLK = 2'd1, U_POLY = 2'd2, U_Z = 2'd3;
/* the words of a line */
localparam [2:0] LINE_LAST = 3'd7;
/* the memory port's clients */
localparam [2:0] M_NONE = 3'd0, M_SF = 3'd1, M_BF = 3'd2, M_BL = 3'd3, M_PF = 3'd4;

/* ---- the shared command FIFO ---- */
reg  [63:0] cq [0:(1<<CQ_BITS)-1];
reg  [CQ_BITS:0] cq_wp, cq_rp;
wire [CQ_BITS:0] cq_used = cq_wp - cq_rp;
wire        cq_empty = (cq_wp == cq_rp);
assign c_full = cq_used[CQ_BITS];
reg  [63:0] cq_head;
always @(posedge clk)
begin
/* written; the head read (registered: valid the clock after the read pointer moved) */
    if (c_we && !c_full)
    begin
        cq[cq_wp[CQ_BITS-1:0]] <= c_data;
    end
    cq_head <= cq[cq_rp[CQ_BITS-1:0]];
end

/* the line words reach the units registered, with their valid */
reg  [31:0] rd_q;
always @(posedge clk)
begin
    rd_q <= a_rdat;
end

/* ---- the shared memories ---- */
wire [24:0] c8_ra, c4_ra;
wire [31:0] c8_q, c4_q;
wire        c8_hit, c4_hit, c8_busy, c4_busy;
wire        c8_we, c4_we, c8_twe, c4_twe;
wire [24:2] c8_waddr, c4_waddr;
wire [3:0]  c4_be;
wire [31:0] c4_wd;
reg         c8_fl, c4_fl;
wire        s_kflush, b_kflush;
lq_cache #(.LINE_BITS(8)) u_c8 (
    .clk(clk), .rst_n(rst_n), .flush(c8_fl || s_kflush), .busy(c8_busy), .ra(c8_ra), .q(c8_q), .hit(c8_hit),
    .w_we(c8_we), .w_addr(c8_waddr), .w_be(4'b1111), .w_d(rd_q), .t_we(c8_twe), .t_line(c8_waddr[24:5])
);
lq_cache #(.LINE_BITS(7)) u_c4 (
    .clk(clk), .rst_n(rst_n), .flush(c4_fl || b_kflush), .busy(c4_busy), .ra(c4_ra), .q(c4_q), .hit(c4_hit),
    .w_we(c4_we), .w_addr(c4_waddr), .w_be(c4_be), .w_d(c4_wd), .t_we(c4_twe), .t_line(c4_waddr[24:5])
);
/* the colormap */
reg  [31:0] cm [0:4095];
reg  [31:0] cm_q;
wire [13:2] cm_ra;
wire        b_mwe;
wire [13:2] b_mwaddr;
always @(posedge clk)
begin
/* the load's words; the word read */
    if (b_mwe)
    begin
        cm[b_mwaddr] <= rd_q;
    end
    cm_q <= cm[cm_ra];
end

/* ---- the units ---- */
reg         d_we [0:3];
reg  [63:0] d_data;
wire        u_full [0:3];
wire        u_busy [0:3];
/* span */
wire        s_freq, s_preq;
wire [24:5] s_fline;
wire [24:0] s_paddr, s_kra;
wire [7:0]  s_pdata;
wire        s_kwe, s_ktwe;
wire [24:2] s_kwaddr;
reg         s_fvalid;
wire        s_pready;
/* blocks */
wire        b_lreq, b_freq, b_wreq, b_kwe, b_ktwe;
wire [24:2] b_laddr, b_waddr, b_kwaddr;
wire [24:5] b_fline;
wire [24:0] b_kra;
wire [13:2] b_mra;
wire [31:0] b_wdata;
wire [3:0]  b_wbe;
reg         b_lvalid, b_fvalid;
reg  [31:0] b_ldata;
wire        b_wready;
/* poly */
wire        p_freq, p_wreq, p_kwe, p_ktwe, p_zwe, p_ztwe;
wire [24:5] p_fline;
wire [24:0] p_kra, p_zra;
wire [24:2] p_kwaddr, p_zwaddr, p_waddr;
wire [3:0]  p_zbe, p_wbe;
wire [31:0] p_zwd, p_wdata;
wire [13:2] p_mra;
reg         p_fvalid;
wire        p_wready;
/* z */
wire        z_wreq;
wire [24:2] z_waddr;
wire [31:0] z_wdata;
wire [3:0]  z_wbe;
wire        z_wready;

/* who has the shared memories */
reg  [1:0]  own8, own4, cur;

lq_span #(.CQ_BITS(UQ_BITS)) u_span (
    .clk(clk), .rst_n(rst_n), .c_we(d_we[U_SPAN]), .c_data(d_data), .c_full(u_full[U_SPAN]), .busy(u_busy[U_SPAN]),
    .f_req(s_freq), .f_line(s_fline), .f_valid(s_fvalid), .f_data(rd_q),
    .k_ra(s_kra), .k_q(c8_q), .k_hit(c8_hit), .k_we(s_kwe), .k_waddr(s_kwaddr), .k_twe(s_ktwe), .k_flush(s_kflush), .k_busy(c8_busy),
    .p_req(s_preq), .p_addr(s_paddr), .p_data(s_pdata), .p_ready(s_pready)
);
lq_blocks #(.CQ_BITS(UQ_BITS)) u_blocks (
    .clk(clk), .rst_n(rst_n), .c_we(d_we[U_BLK]), .c_data(d_data), .c_full(u_full[U_BLK]), .busy(u_busy[U_BLK]),
    .l_req(b_lreq), .l_addr(b_laddr), .l_valid(b_lvalid), .l_data(b_ldata),
    .f_req(b_freq), .f_line(b_fline), .f_valid(b_fvalid), .f_data(rd_q),
    .k_ra(b_kra), .k_q(c4_q), .k_hit(c4_hit), .k_we(b_kwe), .k_waddr(b_kwaddr), .k_twe(b_ktwe), .k_flush(b_kflush), .k_busy(c4_busy),
    .m_ra(b_mra), .m_q(cm_q), .m_we(b_mwe), .m_waddr(b_mwaddr),
    .w_req(b_wreq), .w_addr(b_waddr), .w_data(b_wdata), .w_be(b_wbe), .w_ready(b_wready)
);
lq_poly #(.CQ_BITS(UQ_BITS)) u_poly (
    .clk(clk), .rst_n(rst_n), .c_we(d_we[U_POLY]), .c_data(d_data), .c_full(u_full[U_POLY]), .busy(u_busy[U_POLY]),
    .f_req(p_freq), .f_line(p_fline), .f_valid(p_fvalid), .f_data(rd_q),
    .k_ra(p_kra), .k_q(c8_q), .k_hit(c8_hit), .k_we(p_kwe), .k_waddr(p_kwaddr), .k_twe(p_ktwe), .k_busy(c8_busy),
    .z_ra(p_zra), .z_q(c4_q), .z_hit(c4_hit), .z_we(p_zwe), .z_waddr(p_zwaddr), .z_be(p_zbe), .z_wd(p_zwd), .z_twe(p_ztwe), .z_busy(c4_busy),
    .m_ra(p_mra), .m_q(cm_q),
    .w_req(p_wreq), .w_addr(p_waddr), .w_data(p_wdata), .w_be(p_wbe), .w_ready(p_wready)
);
lq_zspan #(.CQ_BITS(UQ_BITS)) u_z (
    .clk(clk), .rst_n(rst_n), .c_we(d_we[U_Z]), .c_data(d_data), .c_full(u_full[U_Z]), .busy(u_busy[U_Z]),
    .w_req(z_wreq), .w_addr(z_waddr), .w_data(z_wdata), .w_be(z_wbe), .w_ready(z_wready)
);

/* the shared memories' ports, by owner */
assign c8_ra    = (own8 == U_POLY) ? p_kra : s_kra;
assign c8_we    = (own8 == U_POLY) ? p_kwe : s_kwe;
assign c8_waddr = (own8 == U_POLY) ? p_kwaddr : s_kwaddr;
assign c8_twe   = (own8 == U_POLY) ? p_ktwe : s_ktwe;
assign c4_ra    = (own4 == U_POLY) ? p_zra : b_kra;
assign c4_we    = (own4 == U_POLY) ? p_zwe : b_kwe;
assign c4_waddr = (own4 == U_POLY) ? p_zwaddr : b_kwaddr;
assign c4_be    = (own4 == U_POLY) ? p_zbe : 4'b1111;
assign c4_wd    = (own4 == U_POLY) ? p_zwd : rd_q;
assign c4_twe   = (own4 == U_POLY) ? p_ztwe : b_ktwe;
assign cm_ra    = (cur == U_POLY) ? p_mra : b_mra;

/* ---- dispatch ---- */
reg         hd_v;
reg         z_dirty;
wire [1:0]  hd_u = cq_head[61:60];
/* the units a command must wait for: every other one that is busy, except the span / z span pair (the */
/* frame and the z buffer, no shared memory: they draw at the same time) */
wire        others_idle = ((hd_u == U_SPAN) || (hd_u == U_Z) || !u_busy[U_SPAN]) &&
                          ((hd_u == U_BLK) || !u_busy[U_BLK]) &&
                          ((hd_u == U_POLY) || !u_busy[U_POLY]) &&
                          ((hd_u == U_Z) || (hd_u == U_SPAN) || !u_busy[U_Z]);
wire        hd_go = hd_v && !d_we[0] && !d_we[1] && !d_we[2] && !d_we[3] && !u_full[hd_u] && others_idle;
always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
        cq_wp   <= {(CQ_BITS+1){1'b0}};
        cq_rp   <= {(CQ_BITS+1){1'b0}};
        hd_v    <= 1'b0;
        cur     <= U_SPAN;
        own8    <= U_SPAN;
        own4    <= U_BLK;
        z_dirty <= 1'b1;
        c8_fl   <= 1'b0;
        c4_fl   <= 1'b0;
        d_we[0] <= 1'b0;
        d_we[1] <= 1'b0;
        d_we[2] <= 1'b0;
        d_we[3] <= 1'b0;
        d_data  <= 64'd0;
    end
    else
    begin
/* in */
        if (c_we && !c_full)
        begin
            cq_wp <= cq_wp + 1'b1;
        end
        d_we[0] <= 1'b0;
        d_we[1] <= 1'b0;
        d_we[2] <= 1'b0;
        d_we[3] <= 1'b0;
        c8_fl   <= 1'b0;
        c4_fl   <= 1'b0;
/* the head valid one clock after the pointer moved */
        hd_v <= !cq_empty && !hd_go && !(hd_v && hd_go);
        if (hd_go)
        begin
            d_we[hd_u] <= 1'b1;
            d_data     <= cq_head;
            cur        <= hd_u;
            cq_rp      <= cq_rp + 1'b1;
/* the shared caches change hands; the z buffer may have changed for the models */
            if ((hd_u == U_POLY) && (own8 != U_POLY))
            begin
                c8_fl <= 1'b1;
                own8  <= U_POLY;
            end
            if ((hd_u == U_SPAN) && (own8 != U_SPAN))
            begin
                c8_fl <= 1'b1;
                own8  <= U_SPAN;
            end
            if ((hd_u == U_POLY) && ((own4 != U_POLY) || z_dirty || (cq_head[63:62] == 2'b00)))
            begin
                c4_fl   <= 1'b1;
                own4    <= U_POLY;
                z_dirty <= 1'b0;
            end
            if ((hd_u == U_BLK) && (own4 != U_BLK))
            begin
                c4_fl <= 1'b1;
                own4  <= U_BLK;
            end
            if (hd_u != U_POLY)
            begin
                z_dirty <= 1'b1;
            end
        end
    end

/* ---- the span unit's pixels into words ---- */
reg         cw_v, sw_v;
reg  [24:2] cw_a, sw_a;
reg  [31:0] cw_d, sw_d;
reg  [3:0]  cw_be, sw_be;
wire        cw_other = cw_v && (cw_a != s_paddr[24:2]);
/* a byte is taken unless it starts a new word while the finished one still waits */
assign s_pready = !(cw_other && sw_v);

/* ---- the write port: one word per clock into lq_bus's FIFO ---- */
wire        g_s = !a_wfull && sw_v;
wire        g_b = !a_wfull && !g_s && b_wreq;
wire        g_p = !a_wfull && !g_s && !g_b && p_wreq;
wire        g_z = !a_wfull && !g_s && !g_b && !g_p && z_wreq;
assign b_wready = g_b;
assign p_wready = g_p;
assign z_wready = g_z;

/* ---- the memory port's reads ---- */
reg  [2:0]  own;
reg  [2:0]  k;
reg         sf_p, bf_p, pf_p;
reg  [24:5] sf_line, bf_line, pf_line;
always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
        own      <= M_NONE;
        k        <= 3'd0;
        sf_p     <= 1'b0;
        bf_p     <= 1'b0;
        pf_p     <= 1'b0;
        a_tgl    <= 1'b0;
        a_wr     <= 1'b0;
        s_fvalid <= 1'b0;
        b_fvalid <= 1'b0;
        p_fvalid <= 1'b0;
        b_lvalid <= 1'b0;
        cw_v     <= 1'b0;
        sw_v     <= 1'b0;
    end
    else
    begin
/* one-clock answers */
        s_fvalid <= 1'b0;
        b_fvalid <= 1'b0;
        p_fvalid <= 1'b0;
        b_lvalid <= 1'b0;
/* a write into lq_bus's FIFO */
        a_wr <= g_s || g_b || g_p || g_z;
        if (g_s)
        begin
            a_waddr <= sw_a;
            a_wdat  <= sw_d;
            a_wbe   <= sw_be;
        end
        else if (g_b)
        begin
            a_waddr <= b_waddr;
            a_wdat  <= b_wdata;
            a_wbe   <= b_wbe;
        end
        else if (g_p)
        begin
            a_waddr <= p_waddr;
            a_wdat  <= p_wdata;
            a_wbe   <= p_wbe;
        end
        else
        begin
            a_waddr <= z_waddr;
            a_wdat  <= z_wdata;
            a_wbe   <= z_wbe;
        end
/* the fill requests (pulses) kept until served */
        if (s_freq)
        begin
            sf_p    <= 1'b1;
            sf_line <= s_fline;
        end
        if (b_freq)
        begin
            bf_p    <= 1'b1;
            bf_line <= b_fline;
        end
        if (p_freq)
        begin
            pf_p    <= 1'b1;
            pf_line <= p_fline;
        end
/* the span unit's bytes: into the word, the finished word to the out slot */
        if (g_s)
        begin
            sw_v <= 1'b0;
        end
        if (s_preq && s_pready)
        begin
            if (!cw_v || cw_other)
            begin
                cw_be <= 4'b0001 << s_paddr[1:0];
            end
            else
            begin
                cw_be <= cw_be | (4'b0001 << s_paddr[1:0]);
            end
            if (cw_other)
            begin
                sw_v  <= 1'b1;
                sw_a  <= cw_a;
                sw_d  <= cw_d;
                sw_be <= cw_be;
            end
            cw_v <= 1'b1;
            cw_a <= s_paddr[24:2];
            cw_d[{s_paddr[1:0], 3'd0} +: 8] <= s_pdata;
        end
        else if (cw_v && !sw_v && !s_preq && !u_busy[U_SPAN])
        begin
/* the span unit is done: its last word out */
            sw_v  <= 1'b1;
            sw_a  <= cw_a;
            sw_d  <= cw_d;
            sw_be <= cw_be;
            cw_v  <= 1'b0;
        end
        case (own)
/* the next line read */
            M_NONE:
                if (sf_p)
                begin
                    own    <= M_SF;
                    sf_p   <= 1'b0;
                    a_addr <= {sf_line, 3'd0};
                    a_tgl  <= !a_tgl;
                    k      <= 3'd0;
                end
                else if (pf_p)
                begin
                    own    <= M_PF;
                    pf_p   <= 1'b0;
                    a_addr <= {pf_line, 3'd0};
                    a_tgl  <= !a_tgl;
                    k      <= 3'd0;
                end
                else if (bf_p)
                begin
                    own    <= M_BF;
                    bf_p   <= 1'b0;
                    a_addr <= {bf_line, 3'd0};
                    a_tgl  <= !a_tgl;
                    k      <= 3'd0;
                end
                else if (b_lreq && !b_lvalid)
                begin
                    own    <= M_BL;
                    a_addr <= b_laddr;
                    a_tgl  <= !a_tgl;
                    k      <= 3'd0;
                end
/* a line: its 8 words to the unit (the lightmap word picked from them) */
            default:
                if (a_valid)
                begin
                    s_fvalid <= (own == M_SF);
                    b_fvalid <= (own == M_BF);
                    p_fvalid <= (own == M_PF);
                    if ((own == M_BL) && (k == a_addr[4:2]))
                    begin
                        b_lvalid <= 1'b1;
                        b_ldata  <= a_rdat;
                    end
                    k <= k + 3'd1;
                    if (k == LINE_LAST)
                    begin
                        own <= M_NONE;
                    end
                end
        endcase
    end

/* busy: commands queued or in a unit, memory work open, writes not yet in the SDRAM */
assign busy = !cq_empty || hd_v || d_we[0] || d_we[1] || d_we[2] || d_we[3] || u_busy[0] || u_busy[1] || u_busy[2] ||
              u_busy[3] || cw_v || sw_v || (own != M_NONE) || sf_p || bf_p || pf_p || a_wr || !a_wempty;

endmodule

`default_nettype wire
