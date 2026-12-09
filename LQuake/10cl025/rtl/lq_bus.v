/* lq_bus -- LQuake: the SDRAM side of the CPU's buses, the frame fetch, the ESP32's port and the drawing */
/* units' port (LDoom's dm_bus with the units' line reads and their posted write FIFO) */
/* */
/* Runs at clk_sd (132 MHz) with the SDRAM controller (LMega's md_sdram, unchanged, CAS latency 3, run reads */
/* of RUN = 16 words). The CPU (VexRiscv, its two Wishbone buses) runs at clk (66 MHz) from the same */
/* PLL, rising edges aligned: every second clk_sd edge is also a clk edge ("E0"), the others are */
/* "E1". The CPU changes its bus signals at E0 edges and samples ack / data at E0 edges; this */
/* module looks at the CPU's signals and changes the ack / data it returns only at E1 edges, so */
/* each answer is seen by exactly one CPU edge. e1 below = "this edge is an E1": the toggle tgl56 */
/* of the clk domain, sampled twice, has just changed before an E0 edge and not before an E1. */
/* */
/* Reads (instruction bus, data bus; only SDRAM addresses reach this module): the whole 32-byte */
/* line of the address is read with one run read (16 x 16 bits) into a line buffer of that bus, */
/* then every beat of the CPU's line refill that lies in the line is answered at once (one beat */
/* per CPU clock). A single uncached read takes its line the same way. A CPU write into a line */
/* that a buffer holds (or is being filled into it) and every ESP32 write make the buffer invalid. */
/* Writes (data bus): posted into an 8-entry FIFO and acknowledged at once; the FIFO is written */
/* to the SDRAM as one or two 16-bit / 8-bit writes per entry (by the byte selects). A line is */
/* read only while no write to that line waits in the FIFO, so the CPU always reads what it */
/* wrote (also the code the boot ROM copied). wf_empty tells the CPU side (I/O writes wait for */
/* it, so the ESP32 and the video see everything written before). */
/* */
/* The drawing units (lq_accel): a line read (a_tgl) is taken when none of their writes waits; its 8 words */
/* go back one per CPU clock (E1 edges). Their writes (a word with byte enables, a_wr for one CPU clock) go */
/* into their own 8-entry FIFO, written to the SDRAM in turn with the CPU's FIFO; a_wfull at 6 entries. A */
/* unit's write into a line a CPU line buffer holds makes that buffer invalid. */
/* SDRAM users, by priority: the ESP32's byte port, the frame fetch (dm_video), the data bus, */
/* the instruction bus, the units' line reads, the two write FIFOs in turn (a full FIFO stops its writer). */
`default_nettype none

module lq_bus (
    input  wire        clk_sd,
    input  wire        rst_sd_n,
/* the clk domain's toggle (every clk edge) */
    input  wire        tgl56,
/* the CPU in reset: no request is taken */
    input  wire        cpu_rst,

/* instruction bus (SDRAM addresses only): word address, request */
    input  wire        ib_stb,
    input  wire [29:0] ib_adr,
    output reg         ib_ack,
    output reg  [31:0] ib_dat,

/* data bus (SDRAM addresses only) */
    input  wire        db_stb,
    input  wire        db_we,
    input  wire [29:0] db_adr,
    input  wire [3:0]  db_sel,
    input  wire [31:0] db_wdat,
    output reg         db_ack,
    output reg  [31:0] db_rdat,
/* the write FIFO is empty */
    output reg         wf_empty,

/* frame fetch: a run of 16 words from v_addr (32-byte aligned); v_stb per word, v_done at the end */
    input  wire        v_req,
    input  wire [24:0] v_addr,
    output reg         v_stb,
    output reg  [15:0] v_data,
    output reg         v_done,

/* the ESP32's byte port: a request toggles x_tgl, the answer toggles x_done (x_dout valid) */
    input  wire        x_tgl,
    input  wire        x_we,
    input  wire [24:0] x_addr,
    input  wire [7:0]  x_din,
    output reg         x_done,
    output reg  [7:0]  x_dout,

/* the drawing units' port (clk domain): a line read toggles a_tgl (a_addr held) and returns the 32-byte */
/* line as 8 words (a_valid, one per clk); a write (a_wr for one clk, word with byte enables) goes into */
/* their write FIFO at once unless a_wfull; a_wempty: all their writes are in the SDRAM */
    input  wire        a_tgl,
    input  wire [24:2] a_addr,
    output reg         a_valid,
    output reg  [31:0] a_rdat,
    input  wire        a_wr,
    input  wire [24:2] a_waddr,
    input  wire [31:0] a_wdat,
    input  wire [3:0]  a_wbe,
    output reg         a_wfull,
    output reg         a_wempty,

/* SDRAM pins (the top level drives DQ) */
    output wire        sd_cke,
    output wire        sd_cs_n,
    output wire        sd_ras_n,
    output wire        sd_cas_n,
    output wire        sd_we_n,
    output wire [1:0]  sd_ba,
    output wire [12:0] sd_a,
    output wire [1:0]  sd_dqm,
    output wire [15:0] sd_dq_o,
    output wire        sd_dq_oe,
    input  wire [15:0] sd_dq_i
);

/* the SDRAM controller: byte address bits, clock, words of a run */
localparam integer ADDR_BITS = 25;
localparam integer SD_MHZ = 132;
/* CAS latency 3 at 132 MHz (the -6 part's access time is 5 ns with CL3, 6 ns with CL2) */
localparam integer SD_CL = 3;
localparam integer RUN = 16;
/* the write FIFO: entries */
localparam integer WF_N = 8;
/* the SDRAM's word address bits in the CPU's word address (32 MB = 2^23 words); a line's */
localparam integer WADR_BITS = 23;
localparam integer LINE_BITS = WADR_BITS - 3;
/* the owners of the SDRAM controller */
localparam [2:0] O_NONE = 3'd0;
localparam [2:0] O_VID = 3'd1;
localparam [2:0] O_X = 3'd2;
localparam [2:0] O_WF = 3'd3;
localparam [2:0] O_D = 3'd4;
localparam [2:0] O_I = 3'd5;
localparam [2:0] O_AR = 3'd6;
localparam [2:0] O_AW = 3'd7;
/* the units' write FIFO: entries, the fill level that reads as full (a push may be on its way) */
localparam integer AF_N = 8;
localparam [3:0] AF_FULL = 4'd6;

/* ---- E0 / E1 ---- */
reg tq = 1'b0, tq2 = 1'b0;
always @(posedge clk_sd)
begin
    tq  <= tgl56;
/* the toggle as seen one edge earlier */
    tq2 <= tq;
end
/* the next edge is an E1 when the toggle has not just changed */
wire e1 = (tq == tq2);

/* ---- the SDRAM controller ---- */
reg         m_req, m_we, m_wide, m_run;
reg  [24:0] m_addr;
reg  [7:0]  m_din, m_dhi;
/* the controller's answers */
wire        m_ack, m_ready, m_stb;
wire [7:0]  m_dout;
wire [15:0] m_dout_w;

/* the controller (LMega's, unchanged) */
md_sdram #(.ADDR_BITS(ADDR_BITS), .CLK_MHZ(SD_MHZ), .CAS_LATENCY(SD_CL), .RUN(RUN)) u_ram (
    .clk      (clk_sd),
    .rst_n    (rst_sd_n),
    .req      (m_req),
    .we       (m_we),
    .addr     (m_addr),
    .din      (m_din),
    .wide     (m_wide),
    .din_hi   (m_dhi),
    .run      (m_run),
    .run_stb  (m_stb),
    .dout     (m_dout),
    .dout_w   (m_dout_w),
    .ack      (m_ack),
    .ready    (m_ready),
    .sd_cke   (sd_cke),
    .sd_cs_n  (sd_cs_n),
    .sd_ras_n (sd_ras_n),
    .sd_cas_n (sd_cas_n),
    .sd_we_n  (sd_we_n),
    .sd_ba    (sd_ba),
    .sd_a     (sd_a),
    .sd_dqm   (sd_dqm),
    .sd_dq_o  (sd_dq_o),
    .sd_dq_oe (sd_dq_oe),
    .sd_dq_i  (sd_dq_i)
);

/* ---- the write FIFO (registers): word address, selects, data; which places hold an entry ---- */
reg  [WADR_BITS-1:0] wf_a [0:WF_N-1];
reg  [3:0]           wf_s [0:WF_N-1];
reg  [31:0]          wf_d [0:WF_N-1];
/* which places hold an entry */
reg  [WF_N-1:0]      wf_v;
reg  [2:0]           wf_wp, wf_rp;
/* the head */
wire [WADR_BITS-1:0] wf_adr = wf_a[wf_rp];
wire [3:0]  wf_sel = wf_s[wf_rp];
wire [31:0] wf_dat = wf_d[wf_rp];
/* all eight places taken */
wire        wf_full = &wf_v;
/* a CPU write goes in at this E1 edge */
wire        wf_push = e1 && !cpu_rst && db_stb && db_we && !wf_full;
/* The arbiter sees the CPU's read requests through two register stages (the CPU's bus signals */
/* come from the clk domain; deciding on them within one clk_sd period does not meet timing): */
/* stage 1 copies them, stage 2 decides whether a fill is wanted. */
reg         r1_d, r1_i;
reg  [WADR_BITS-4:0] r1_dl, r1_il;
always @(posedge clk_sd)
begin
/* a read request and its line, as seen on this edge */
    r1_d  <= !cpu_rst && db_stb && !db_we;
    r1_dl <= db_adr[WADR_BITS-1:3];
    r1_i  <= !cpu_rst && ib_stb;
/* the instruction bus's line */
    r1_il <= ib_adr[WADR_BITS-1:3];
end
/* the FIFO holds a write into the line of a request */
reg  [WF_N-1:0] conf_d, conf_i;
integer c;
always @(*)
begin
/* for each place */
    for (c = 0; c < WF_N; c = c + 1)
    begin
/* per place: an entry, and its line */
        conf_d[c] = wf_v[c] && (wf_a[c][WADR_BITS-1:3] == r1_dl);
        conf_i[c] = wf_v[c] && (wf_a[c][WADR_BITS-1:3] == r1_il);
    end
end

/* ---- line buffers of the two buses: 8 words each, their line, valid ---- */
reg  [31:0] lb_i [0:7];
reg  [31:0] lb_d [0:7];
reg  [LINE_BITS-1:0] li_line, ld_line;
/* valid */
reg         li_ok, ld_ok;
/* a write into the line while it was being filled: the fill does not count */
reg         li_bad, ld_bad;
wire        i_hit = li_ok && (ib_adr[WADR_BITS-1:3] == li_line);
wire        d_hit = ld_ok && (db_adr[WADR_BITS-1:3] == ld_line);
/* the line of a write pushed now */
wire [LINE_BITS-1:0] push_line = db_adr[WADR_BITS-1:3];

/* ---- the accelerators' port: the request toggle, the line read, its words out, the write's high half ---- */
reg         at_q, at_seen;
wire        a_pend = (at_q != at_seen);
reg  [31:0] lb_a [0:7];
/* the units' write FIFO (registers): word address, byte enables, data; count, pointers; the head's half */
reg  [22:0] af_a [0:AF_N-1];
reg  [3:0]  af_s [0:AF_N-1];
reg  [31:0] af_d [0:AF_N-1];
reg  [3:0]  af_n;
reg  [2:0]  af_wp, af_rp;
reg         af_half;
wire        af_push = e1 && a_wr;
wire [22:0] ah_adr = af_a[af_rp];
wire [3:0]  ah_sel = af_s[af_rp];
wire [31:0] ah_dat = af_d[af_rp];
/* the head's sub-access (as the CPU's FIFO): this half's selects, address, bytes; the last half */
wire [1:0]  ah_hsel = af_half ? ah_sel[3:2] : ah_sel[1:0];
wire [15:0] ah_hdat = af_half ? ah_dat[31:16] : ah_dat[15:0];
wire [24:0] ah_base = {ah_adr, af_half, 1'b0};
wire        ah_last = af_half || (ah_sel[3:2] == 2'b00);
/* the next write: the units' FIFO when it was not last (alternating with the CPU's) */
reg         wr_turn;
reg         a_out;
/* a line read is complete (toggle, main block) and seen (E1 block) */
reg         a_rt, a_rs;
reg  [2:0]  a_k;
always @(posedge clk_sd)
begin
/* the toggle, registered (the same PLL: one stage) */
    at_q <= a_tgl;
end

/* ---- the controller's owner, the run's word count, the FIFO entry's half ---- */
reg  [2:0]  own;
reg  [3:0]  run_i;
reg         wf_half;
/* the ESP32's request toggle, synchronised */
reg  [2:0]  xt_s;
wire        x_pend = xt_s[2] != x_done;

/* the sub-access of the FIFO head: the half's selects, address and bytes */
wire [1:0]  h_sel = wf_half ? wf_sel[3:2] : wf_sel[1:0];
wire [15:0] h_dat = wf_half ? wf_dat[31:16] : wf_dat[15:0];
wire [24:0] h_base = {wf_adr, wf_half, 1'b0};
/* the head entry is finished after this half */
wire        h_last = wf_half || (wf_sel[3:2] == 2'b00);

/* the stage-2 requests, and the arbiter taking one on this edge */
reg         rq_d, rq_i;
wire        rq_go_d = (own == O_NONE) && !v_req && !x_pend && rq_d;
/* the accelerators: after the CPU's reads */
wire        a_go = (own == O_NONE) && !v_req && !x_pend && !rq_d && !rq_i && a_pend && (af_n == 4'd0);
wire        rq_go_i = (own == O_NONE) && !v_req && !x_pend && !rq_d && rq_i;
/* stage 2: a fill is wanted when the line is not held, no write into it waits, no fill of that */
/* bus is on its way and none ends now (its line is held from the next edge on) */
reg  [WADR_BITS-4:0] rq_dl, rq_il;
always @(posedge clk_sd or negedge rst_sd_n)
    if (!rst_sd_n)
    begin
/* no requests */
        rq_d  <= 1'b0;
        rq_i  <= 1'b0;
        rq_dl <= {LINE_BITS{1'b0}};
/* no lines */
        rq_il <= {LINE_BITS{1'b0}};
    end
    else
    begin
        rq_d  <= r1_d && !cpu_rst && !(ld_ok && (ld_line == r1_dl)) && !(|conf_d) && (own != O_D) && !rq_go_d;
        rq_dl <= r1_dl;
/* the same for the instruction bus */
        rq_i  <= r1_i && !cpu_rst && !(li_ok && (li_line == r1_il)) && !(|conf_i) && (own != O_I) && !rq_go_i;
        rq_il <= r1_il;
    end

/* the units' FIFO's head leaves: an empty last half in the arbiter, or its last write done */
wire        af_arb = (own == O_NONE) && !v_req && !x_pend && !rq_d && !rq_i && !(a_pend && (af_n == 4'd0)) &&
                     (af_n != 4'd0) && (wr_turn || !wf_v[wf_rp]);
wire        af_pop = (af_arb && (ah_hsel == 2'b00) && ah_last) || (m_ack && (own == O_AW) && ah_last);
/* the FIFO's head leaves (in the arbiter or at the end of its last write) */
reg         pop;
always @(*)
begin
    pop = 1'b0;
/* a half without bytes, the last one */
    if ((own == O_NONE) && !v_req && !x_pend && !rq_d && !rq_i && !(a_pend && (af_n == 4'd0)) && !(wr_turn && (af_n != 4'd0)) && wf_v[wf_rp] && (h_sel == 2'b00) && h_last)
    begin
        pop = 1'b1;
    end
    if (m_ack && (own == O_WF) && h_last)
    begin
/* the head leaves without a write */
        pop = 1'b1;
    end
end

integer k;
always @(posedge clk_sd or negedge rst_sd_n)
/* reset: nobody owns the controller, nothing held */
    if (!rst_sd_n)
    begin
        m_req    <= 1'b0;
        m_we     <= 1'b0;
/* a byte access */
        m_wide   <= 1'b0;
        m_run    <= 1'b0;
        m_addr   <= 25'd0;
/* no data */
        m_din    <= 8'd0;
        m_dhi    <= 8'd0;
/* nobody owns the controller */
        own      <= O_NONE;
        run_i    <= 4'd0;
        wf_half  <= 1'b0;
/* the FIFO empty */
        wf_v     <= {WF_N{1'b0}};
        wf_wp    <= 3'd0;
        wf_rp    <= 3'd0;
/* empty */
        wf_empty <= 1'b1;
        xt_s     <= 3'd0;
        x_done   <= 1'b0;
/* no answer to the ESP32 yet */
        x_dout   <= 8'd0;
/* no line held */
        li_ok    <= 1'b0;
        ld_ok    <= 1'b0;
        li_bad   <= 1'b0;
/* no line spoiled */
        ld_bad   <= 1'b0;
        li_line  <= {LINE_BITS{1'b0}};
        ld_line  <= {LINE_BITS{1'b0}};
/* no frame data */
        v_stb    <= 1'b0;
        v_data   <= 16'd0;
        v_done   <= 1'b0;
/* the units' port idle */
        at_seen  <= 1'b0;
        af_n     <= 4'd0;
        af_wp    <= 3'd0;
        af_rp    <= 3'd0;
        af_half  <= 1'b0;
        a_wfull  <= 1'b0;
        a_wempty <= 1'b1;
        wr_turn  <= 1'b0;
        a_rt     <= 1'b0;
    end
    else
    begin
/* defaults: one-cycle pulses */
        m_req  <= 1'b0;
        v_stb  <= 1'b0;
        v_done <= 1'b0;
/* the ESP32's request toggle */
        xt_s   <= {xt_s[1:0], x_tgl};
/* the FIFO: a write in, the head out; empty for the CPU side */
        if (wf_push)
        begin
            wf_a[wf_wp] <= db_adr[WADR_BITS-1:0];
            wf_s[wf_wp] <= db_sel;
/* the data */
            wf_d[wf_wp] <= db_wdat;
            wf_wp <= wf_wp + 3'd1;
/* a held or filling line of that address is old now */
            if (push_line == li_line)
            begin
                li_ok  <= 1'b0;
                li_bad <= 1'b1;
            end
/* the same for the data line */
            if (push_line == ld_line)
            begin
                ld_ok  <= 1'b0;
                ld_bad <= 1'b1;
            end
        end
/* the head leaves */
        if (pop)
        begin
            wf_rp   <= wf_rp + 3'd1;
            wf_half <= 1'b0;
        end
/* which places hold an entry */
        wf_v     <= (wf_v | (wf_push ? (8'd1 << wf_wp) : 8'd0)) & ~(pop ? (8'd1 << wf_rp) : 8'd0);
        wf_empty <= ((wf_v | (wf_push ? (8'd1 << wf_wp) : 8'd0)) & ~(pop ? (8'd1 << wf_rp) : 8'd0)) == 8'd0;
/* the units' FIFO: a write in (a CPU line buffer of that line is old now), the head out at its last half */
        if (af_push)
        begin
            af_a[af_wp] <= a_waddr[24:2];
            af_s[af_wp] <= a_wbe;
            af_d[af_wp] <= a_wdat;
            af_wp <= af_wp + 3'd1;
            if (a_waddr[24:5] == li_line)
            begin
                li_ok  <= 1'b0;
                li_bad <= 1'b1;
            end
            if (a_waddr[24:5] == ld_line)
            begin
                ld_ok  <= 1'b0;
                ld_bad <= 1'b1;
            end
        end
        af_n     <= af_n + (af_push ? 4'd1 : 4'd0) - (af_pop ? 4'd1 : 4'd0);
        a_wfull  <= ((af_n + (af_push ? 4'd1 : 4'd0) - (af_pop ? 4'd1 : 4'd0)) >= AF_FULL);
        a_wempty <= ((af_n + (af_push ? 4'd1 : 4'd0) - (af_pop ? 4'd1 : 4'd0)) == 4'd0);
        if (af_pop)
        begin
            af_rp   <= af_rp + 3'd1;
            af_half <= 1'b0;
        end
/* a new owner when the controller is free */
        if (own == O_NONE)
        begin
/* the ESP32's byte port first: the link brings a byte every microsecond and drops one that */
/* finds the last still waiting; one byte is short, the frame fetch has time enough */
            if (x_pend)
            begin
                own    <= O_X;
                m_req  <= 1'b1;
/* read or write */
                m_we   <= x_we;
                m_wide <= 1'b0;
                m_run  <= 1'b0;
/* its address */
                m_addr <= x_addr;
                m_din  <= x_din;
            end
/* the frame fetch */
            else if (v_req)
            begin
                own    <= O_VID;
/* a run of 16 words from the line's start */
                m_req  <= 1'b1;
                m_we   <= 1'b0;
                m_wide <= 1'b1;
/* a run read */
                m_run  <= 1'b1;
                m_addr <= v_addr;
                run_i  <= 4'd0;
            end
            else if (rq_d)
            begin
/* a data line fill */
                own     <= O_D;
                m_req   <= 1'b1;
                m_we    <= 1'b0;
/* 16-bit words */
                m_wide  <= 1'b1;
                m_run   <= 1'b1;
                m_addr  <= {rq_dl, 5'd0};
/* from the first word */
                run_i   <= 4'd0;
                ld_line <= rq_dl;
                ld_ok   <= 1'b0;
/* nothing spoiled it yet */
                ld_bad  <= 1'b0;
            end
            else if (rq_i)
            begin
                own     <= O_I;
/* an instruction line fill */
                m_req   <= 1'b1;
                m_we    <= 1'b0;
                m_wide  <= 1'b1;
/* a run read */
                m_run   <= 1'b1;
                m_addr  <= {rq_il, 5'd0};
                run_i   <= 4'd0;
/* its line */
                li_line <= rq_il;
                li_ok   <= 1'b0;
                li_bad  <= 1'b0;
            end
/* the units: a line read (after all their writes) */
            else if (a_pend && (af_n == 4'd0))
            begin
                at_seen <= at_q;
                m_req   <= 1'b1;
                own     <= O_AR;
                m_we    <= 1'b0;
                m_wide  <= 1'b1;
                m_run   <= 1'b1;
                m_addr  <= {a_addr[24:5], 5'd0};
                run_i   <= 4'd0;
            end
/* the units' writes, in turn with the CPU's */
            else if ((af_n != 4'd0) && (wr_turn || !wf_v[wf_rp]))
            begin
                wr_turn <= 1'b0;
/* a half without bytes is skipped (the last one leaves through af_pop) */
                if (ah_hsel == 2'b00)
                begin
                    if (!ah_last)
                    begin
                        af_half <= 1'b1;
                    end
                end
                else
                begin
                    own    <= O_AW;
                    m_req  <= 1'b1;
                    m_we   <= 1'b1;
                    m_run  <= 1'b0;
                    m_wide <= (ah_hsel == 2'b11);
                    m_addr <= (ah_hsel == 2'b10) ? (ah_base | 25'd1) : ah_base;
                    m_din  <= (ah_hsel == 2'b10) ? ah_hdat[15:8] : ah_hdat[7:0];
                    m_dhi  <= ah_hdat[15:8];
                end
            end
/* the write FIFO */
            else if (wf_v[wf_rp])
            begin
                wr_turn <= 1'b1;
/* a half with no byte selected is skipped (the last one leaves through pop) */
                if (h_sel == 2'b00)
                begin
                    if (!h_last)
                    begin
                        wf_half <= 1'b1;
                    end
                end
                else
                begin
/* a write */
                    own    <= O_WF;
                    m_req  <= 1'b1;
                    m_we   <= 1'b1;
/* single access */
                    m_run  <= 1'b0;
/* both bytes: one 16-bit write; one byte: its lane */
                    m_wide <= (h_sel == 2'b11);
                    m_addr <= (h_sel == 2'b10) ? (h_base | 25'd1) : h_base;
                    m_din  <= (h_sel == 2'b10) ? h_dat[15:8] : h_dat[7:0];
/* the high byte of a 16-bit write */
                    m_dhi  <= h_dat[15:8];
                end
            end
        end
/* the words of a run */
        if (m_stb)
        begin
            run_i <= run_i + 4'd1;
            if (own == O_VID)
            begin
/* a frame word */
                v_stb  <= 1'b1;
                v_data <= m_dout_w;
            end
            else if (own == O_D)
            begin
/* even words: the low half of a 32-bit word, odd: the high half */
                if (run_i[0])
                begin
                    lb_d[run_i[3:1]][31:16] <= m_dout_w;
                end
                else
                begin
                    lb_d[run_i[3:1]][15:0] <= m_dout_w;
                end
            end
/* an accelerator's line */
            else if (own == O_AR)
            begin
                if (run_i[0])
                begin
                    lb_a[run_i[3:1]][31:16] <= m_dout_w;
                end
                else
                begin
                    lb_a[run_i[3:1]][15:0] <= m_dout_w;
                end
            end
/* instruction line */
            else if (own == O_I)
            begin
                if (run_i[0])
                begin
                    lb_i[run_i[3:1]][31:16] <= m_dout_w;
                end
                else
                begin
/* the low half */
                    lb_i[run_i[3:1]][15:0] <= m_dout_w;
                end
            end
        end
/* the access is done */
        if (m_ack)
        begin
            own <= O_NONE;
            case (own)
/* the frame's run is done */
                O_VID: v_done <= 1'b1;
                O_X:
                begin
                    x_dout <= m_dout;
/* the answer */
                    x_done <= xt_s[2];
/* an ESP32 write: no line buffer is trusted any more */
                    if (m_we)
                    begin
                        li_ok <= 1'b0;
                        ld_ok <= 1'b0;
                    end
                end
/* a write: the second half next, or the next entry */
                O_WF:
                begin
                    if (!h_last)
                    begin
                        wf_half <= 1'b1;
                    end
                end
/* a fill counts unless its line was written meanwhile */
                O_D: ld_ok <= !ld_bad && !(wf_push && (push_line == ld_line));
                O_I: li_ok <= !li_bad && !(wf_push && (push_line == li_line));
/* an accelerator's line: out word by word (below) */
                O_AR: a_rt <= !a_rt;
/* a units' write: the second half next, or the next entry */
                O_AW:
                    if (!ah_last)
                    begin
                        af_half <= 1'b1;
                    end
                default: own <= O_NONE;
            endcase
        end
/* a CPU reset forgets the instruction line (the next program may be another) */
        if (cpu_rst)
        begin
            li_ok <= 1'b0;
        end
    end

/* ---- the answers to the CPU and the accelerators (E1 edges only) ---- */
always @(posedge clk_sd or negedge rst_sd_n)
    if (!rst_sd_n)
    begin
        a_out   <= 1'b0;
        a_rs    <= 1'b0;
        a_k     <= 3'd0;
        a_valid <= 1'b0;
        a_rdat  <= 32'd0;
        ib_ack  <= 1'b0;
/* no data */
        ib_dat  <= 32'd0;
        db_ack  <= 1'b0;
        db_rdat <= 32'd0;
    end
/* E1 edges */
    else if (e1)
    begin
/* an accelerator's line, one word per clk */
        a_valid <= a_out;
        a_rdat  <= lb_a[a_k];
        if (a_out)
        begin
            a_k <= a_k + 3'd1;
            if (a_k == 3'd7)
            begin
                a_out <= 1'b0;
            end
        end
        if (a_rt != a_rs)
        begin
            a_rs  <= a_rt;
            a_out <= 1'b1;
            a_k   <= 3'd0;
        end
/* a beat of the line held: answered now; a write: taken by the FIFO */
        ib_ack  <= !cpu_rst && ib_stb && i_hit;
        ib_dat  <= lb_i[ib_adr[2:0]];
        db_ack  <= !cpu_rst && db_stb && ((db_we && !wf_full) || (!db_we && d_hit));
/* the data bus's word */
        db_rdat <= lb_d[db_adr[2:0]];
    end

endmodule

`default_nettype wire
