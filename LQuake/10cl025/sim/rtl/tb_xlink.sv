/* tb_xlink -- LQuake: the ESP32's memory path and the frame fetch (Questa; LDoom's bench with LQuake's parts) */
/* */
/* The ESP32 (an SPI master at 8 MHz, frames as ESP32/v2's esp_hw.cpp sends them) -> esp_link + */
/* tape_loader (unchanged) -> the memory command bridge (taken out of rtl/LQuake.v by run_xlink.sh, */
/* unchanged) -> lq_soc (CPU held as while the game is not started) -> the SDRAM model. The video runs */
/* meanwhile from frame address 0, where a pattern lies. Checks: */
/* - MWR frames of 1024 bytes (as the game files' reads) arrive whole in the SDRAM, across a page change */
/* - the link's error flag (a byte dropped, a read byte late) stays clear */
/* - MRD frames read the bytes back */
/* - every picture line the video fetches is the frame's line, byte for byte */
`timescale 1ns/1ps
`default_nettype none

module tb_xlink;

/* half periods: clk_sd 132 MHz (clk = half of it, same edges), pclk 25.208 MHz */
localparam realtime HSD = 3.7879;
localparam realtime HPX = 19.835;
localparam real T_CK = 2 * HSD;
/* pin delays (as tb_lquake) */
localparam real TCO = 4.0;
localparam real TBACK = 0.5;
localparam real SD_SHIFT = 1.339;
/* the SDRAM's access time at CAS latency 3 */
localparam real T_AC = 5.0;
/* reset time; the DQM pins off; the SDRAM's start-up */
localparam integer RST_NS = 300;
localparam integer DQM_OFF = 3;
localparam integer INIT_NS = 250000;
/* SPI: half period 62.5 ns (8 MHz), MISO taken at the falling edge; frame timing as the ESP32's */
localparam real HALF_NS = 62.5;
localparam integer CS_SETUP_NS = 150;
localparam integer CS_HOLD_NS = 100;
localparam integer FRAME_GAP_NS = 2000;
/* the link's frames: commands, header bytes */
localparam [7:0] CMD_WR = 8'h01;
localparam [7:0] CMD_MWR = 8'h05;
localparam [7:0] CMD_MRD = 8'h06;
localparam [7:0] CMD_STAT = 8'h07;
localparam integer MWR_HDR = 4;
localparam integer MRD_HDR = 5;
localparam integer WR_LEN = 6;
localparam integer STAT_LEN = 6;
/* the bytes of an MWR frame (esp_hw.cpp MWR_BUF_LEN), of an MRD frame (MRD_BUF_LEN) */
localparam integer MWR_BYTES = 1024;
localparam integer MRD_BYTES = 256;
/* the register MCTL (byte address on the link); its page field */
localparam [7:0]  R_MCTL = 8'h48;
localparam integer PAGE_SHIFT = 18;
localparam [24:0] PAGE_MASK = 25'h3FFFF;
/* the test's writes: from 3 KB below a page's end (WAD_BASE's page + 1), so the page changes on the way */
localparam [24:0] X_BASE = 25'h0C3F400;
localparam integer X_FRAMES = 6;
/* the frame the video shows: at 0, 320 x 240 bytes */
localparam integer LINE_BYTES = 320;
localparam integer PIC_LINES = 240;
localparam integer LINE_WORDS = 160;
/* the pattern's multipliers */
localparam integer PAT_MUL = 29;
localparam integer PAT_ADD = 7;
localparam integer XPAT_MUL = 53;
localparam integer XPAT_ADD = 11;
/* bits of a byte, the first bit sent */
localparam integer MSB = 7;
/* mismatches listed */
localparam integer LIST_MAX = 8;
/* the line buffer's halves */
localparam integer HALF_WORDS = 256;

/* clocks: clk_sd and clk from one process, so their edges are the same instants */
reg clk_sd = 1'b0, clk = 1'b0, pclk = 1'b0;
always #(HSD)
begin
    clk_sd = !clk_sd;
    if (clk_sd)
    begin
        clk = !clk;
    end
end
always #(HPX) pclk = !pclk;
reg rst_n = 1'b0;
integer errors = 0;

/* ---- the ESP32's link: tape_loader with esp_link, as LDoom.v connects it ---- */
reg         sck = 1'b0, mosi = 1'b0, cs_n = 1'b1;
wire        miso, irq;
wire        snap_req;
wire [3:0]  snap_cmd;
wire [17:0] snap_addr;
wire [31:0] snap_wdata;
reg         snap_ack;
reg  [31:0] snap_rdata;
wire [31:0] l_mctl, l_mclr;
wire        l_mclr_we;
tape_loader #(.CORE_ID(32'h5132_0001)) u_tape (
    .clk (clk), .rst_n (rst_n), .keys (18'd0), .keyraw (32'd0), .cen_tgl (1'b0), .mic (1'b0), .hold (),
    .tape_on (), .tape_turbo (), .tape_lvl (), .osd_on (), .osd_full (), .osd_we (), .osd_addr (), .osd_data (),
    .int_pos (), .cont_on (), .joy_mode (), .fl_en (), .fl_ncs (), .fl_dclk (), .fl_mosi (), .fl_miso (1'b1),
    .reload (), .mctl (l_mctl), .mstat (32'd0), .mclr (l_mclr), .mclr_we (l_mclr_we),
    .snap_freeze (), .snap_req (snap_req), .snap_cmd (snap_cmd), .snap_addr (snap_addr), .snap_wdata (snap_wdata),
    .snap_frozen (1'b0), .snap_ack (snap_ack), .snap_rdata (snap_rdata),
    .bt_tx (), .bt_rx (1'b1), .esp_sck (sck), .esp_mosi (mosi), .esp_cs_n (cs_n), .esp_miso (miso), .esp_irq (irq)
);

/* ---- the memory command bridge: LQuake.v's own lines ---- */
localparam [3:0] SNAP_MRD = 4'd1;
localparam [3:0] SNAP_MWR = 4'd2;
localparam integer PAGE_BITS = 7;
`include "bridge.vh"

/* ---- the computer: the CPU held (MCTL's run bit clear) ---- */
wire        cke, sd_cs_n, ras_n, cas_n, we_n, dq_oe;
wire [1:0]  ba, dqm;
wire [12:0] a;
wire [15:0] dq_o;
reg  [15:0] dq_i = 16'd0;
wire        f_dclk, f_ncs, f_mosi;
wire [3:0]  vr, vg, vb;
wire        vhs, vvs, vact;
lq_soc #(.BOOT_HEX("../../rtl/lq_boot.hex")) u_soc (
    .clk(clk), .rst_n(rst_n), .clk_sd(clk_sd), .rst_sd_n(rst_n), .pclk(pclk), .prst_n(rst_n),
    .mctl(l_mctl), .mbox(), .mbox_clr(1'b0),
    .x_tgl(x_tgl), .x_we(x_we), .x_addr(x_addr), .x_din(x_din), .x_done(x_done), .x_dout(x_dout),
    .keys(32'd0), .pads(28'd0), .joys(10'd0), .osd_on(1'b0),
    .f_dclk(f_dclk), .f_ncs(f_ncs), .f_mosi(f_mosi), .f_miso(1'b1),
    .sd_cke(cke), .sd_cs_n(sd_cs_n), .sd_ras_n(ras_n), .sd_cas_n(cas_n), .sd_we_n(we_n),
    .sd_ba(ba), .sd_a(a), .sd_dqm(dqm), .sd_dq_o(dq_o), .sd_dq_oe(dq_oe), .sd_dq_i(dq_i),
    .vga_r(vr), .vga_g(vg), .vga_b(vb), .vga_hs(vhs), .vga_vs(vvs), .vga_act(vact), .audio()
);

/* pins as seen by the SDRAM (transport delays) */
reg         m_clk = 0, m_cke = 0, m_cs_n = 1, m_ras_n = 1, m_cas_n = 1, m_we_n = 1;
reg  [1:0]  m_ba = 0, m_dqm = DQM_OFF;
reg  [12:0] m_a = 0;
reg  [15:0] m_dq_drv = 'z;
wire [15:0] m_dq;
always @(clk_sd) m_clk <= #(TCO + SD_SHIFT) ~clk_sd;
/* commands and address, delayed */
always @(cke, sd_cs_n, ras_n, cas_n, we_n, ba, a, dqm)
    {m_cke, m_cs_n, m_ras_n, m_cas_n, m_we_n, m_ba, m_a, m_dqm}
       <= #(TCO) {cke, sd_cs_n, ras_n, cas_n, we_n, ba, a, dqm};
/* the data bus, delayed */
always @(dq_oe, dq_o) m_dq_drv <= #(TCO) (dq_oe ? dq_o : 16'hzzzz);
assign m_dq = m_dq_drv;
always @(m_dq) dq_i <= #(TBACK) m_dq;
sdram_model #(.T_CK(T_CK), .T_AC(T_AC)) u_sdram (
    .clk(m_clk), .cke(m_cke), .cs_n(m_cs_n), .ras_n(m_ras_n), .cas_n(m_cas_n), .we_n(m_we_n),
    .ba(m_ba), .a(m_a), .dqm(m_dqm), .dq(m_dq)
);

/* a byte straight into the SDRAM model: {bank, row, column} */
task automatic sd_poke(input [24:0] ad, input [7:0] v);
    logic [23:0] key;
    logic [15:0] w;
    begin
        key = {ad[11:10], ad[24:12], ad[9:1]};
        w = u_sdram.mem.exists(key) ? u_sdram.mem[key] : 16'h0000;
/* the byte's half */
        if (ad[0])
        begin
            w[15:8] = v;
        end
        else
        begin
            w[7:0] = v;
        end
        u_sdram.mem[key] = w;
    end
endtask
/* a byte out of the model */
function automatic [7:0] sd_peek(input [24:0] ad);
    logic [15:0] w;
    begin
        w = u_sdram.mem.exists({ad[11:10], ad[24:12], ad[9:1]}) ? u_sdram.mem[{ad[11:10], ad[24:12], ad[9:1]}] : 16'h0000;
/* the byte's half */
        sd_peek = ad[0] ? w[15:8] : w[7:0];
    end
endfunction
/* the frame's pattern and the test's bytes */
function automatic [7:0] fpat(input integer i);
    fpat = (i * PAT_MUL + PAT_ADD) ^ (i >> 9);
endfunction
function automatic [7:0] xpat(input integer i);
/* another pattern for the link's bytes */
    xpat = (i * XPAT_MUL + XPAT_ADD) ^ (i >> 7);
endfunction

/* ---- the frame fetch: every line the video has read, against the frame ---- */
integer lines_checked = 0, line_errors = 0, w_i = 0;
reg     busy_q = 1'b0;
reg [15:0] w_got, w_want;
always @(posedge clk_sd)
begin
    busy_q <= u_soc.u_video.f_busy;
/* a line has just come in: its 160 words in the buffer of its parity */
    if (busy_q && !u_soc.u_video.f_busy)
    begin
        for (w_i = 0; w_i < LINE_WORDS; w_i = w_i + 1)
        begin
            w_got = u_soc.u_video.lbuf[(u_soc.u_video.f_line[0] * HALF_WORDS) + w_i];
            w_want = {fpat(u_soc.u_video.f_line * LINE_BYTES + 2 * w_i + 1), fpat(u_soc.u_video.f_line * LINE_BYTES + 2 * w_i)};
/* a wrong word */
            if (w_got !== w_want)
            begin
                if (line_errors < LIST_MAX)
                begin
                    $display("FAIL: video line %0d word %0d: %h, wanted %h", u_soc.u_video.f_line, w_i, w_got, w_want);
                end
                line_errors = line_errors + 1;
            end
        end
        lines_checked = lines_checked + 1;
    end
end

/* ---- the byte port's time: request toggle in the bridge -> answer toggle seen there (clk_sd clocks) ---- */
integer x_clks = 0, x_max = 0;
reg     x_wait = 1'b0;
always @(posedge clk_sd)
begin
/* a request on its way */
    if (x_tgl != xd_s[2])
    begin
        x_clks = x_clks + 1;
        x_wait = 1'b1;
    end
    else if (x_wait)
    begin
/* answered: the longest so far */
        if (x_clks > x_max)
        begin
            x_max = x_clks;
        end
        x_clks = 0;
        x_wait = 1'b0;
    end
end

/* ---- the SPI master: mode 0, MOSI changes at the falling edge, MISO taken at it ---- */
reg [7:0] tx [0:2047];
reg [7:0] rx [0:2047];
task automatic frame(input integer n);
    integer i, b;
    reg [7:0] r;
    begin
        cs_n = 1'b0;
        #(CS_SETUP_NS);
/* every byte, MSB first, back to back (the ESP32's DMA) */
        for (i = 0; i < n; i = i + 1)
        begin
            for (b = MSB; b >= 0; b = b - 1)
            begin
                mosi = tx[i][b];
                #(HALF_NS) sck = 1'b1;
/* the falling edge: MISO taken */
                #(HALF_NS) sck = 1'b0;
                r[b] = miso;
            end
            rx[i] = r;
        end
        #(CS_HOLD_NS) cs_n = 1'b1;
/* a pause between frames */
        #(FRAME_GAP_NS);
    end
endtask
/* a register write */
task automatic wr(input [7:0] r, input [31:0] d);
    begin
        tx[0] = CMD_WR;
        tx[1] = r;
/* the data, high byte first */
        {tx[2], tx[3], tx[4], tx[5]} = d;
        frame(WR_LEN);
    end
endtask
/* the error flag (reading clears it) */
task automatic stat(output reg e);
    integer i;
    begin
        tx[0] = CMD_STAT;
/* dummy bytes */
        for (i = 1; i < STAT_LEN; i = i + 1)
        begin
            tx[i] = 8'd0;
        end
        frame(STAT_LEN);
        e = rx[2][MSB];
    end
endtask

/* ---- the run ---- */
integer i, f, n, bad;
reg [24:0] ad;
reg        e;
initial
begin
/* the frame the video shows */
    for (i = 0; i < LINE_BYTES * PIC_LINES; i = i + 1)
    begin
        sd_poke(i, fpat(i));
    end
    #(RST_NS);
    rst_n = 1'b1;
    #(INIT_NS);
/* an error flag from the start-up goes */
    stat(e);
/* the WAD's load: frames of 1024 bytes, the page set before each run of them as cart.cpp does */
    ad = X_BASE;
    for (f = 0; f < X_FRAMES; f = f + 1)
    begin
        if ((f == 0) || ((ad & PAGE_MASK) == 0))
        begin
/* MCTL: CPU held, the page */
            wr(R_MCTL, ad >> PAGE_SHIFT);
        end
        n = MWR_BYTES;
/* not across a page's end */
        if (((ad & PAGE_MASK) + n) > (PAGE_MASK + 1))
        begin
            n = PAGE_MASK + 1 - (ad & PAGE_MASK);
        end
        tx[0] = CMD_MWR;
        {tx[1], tx[2], tx[3]} = {6'd0, ad[17:0]};
/* the bytes */
        for (i = 0; i < n; i = i + 1)
        begin
            tx[MWR_HDR + i] = xpat(ad - X_BASE + i);
        end
        frame(MWR_HDR + n);
        ad = ad + n;
        $display("%t MWR frame %0d: %0d bytes, next %h", $realtime, f, n, ad);
    end
    stat(e);
    if (e)
    begin
        $display("FAIL: link error flag after the writes (a byte dropped)");
        errors = errors + 1;
    end
/* the bytes in the SDRAM */
    bad = 0;
    for (i = 0; i < (ad - X_BASE); i = i + 1)
    begin
        if (sd_peek(X_BASE + i) !== xpat(i))
        begin
            if (bad < LIST_MAX)
            begin
                $display("FAIL: SDRAM %h = %h, wanted %h", X_BASE + i, sd_peek(X_BASE + i), xpat(i));
            end
            bad = bad + 1;
        end
    end
    $display("written %0d bytes, %0d wrong", ad - X_BASE, bad);
    errors = errors + bad;
/* read back through the link: the last page's first bytes */
    tx[0] = CMD_MRD;
    ad = (X_BASE | PAGE_MASK) + 1;
    {tx[1], tx[2], tx[3]} = {6'd0, ad[17:0]};
    for (i = MRD_HDR - 1; i < MRD_HDR + MRD_BYTES; i = i + 1)
    begin
        tx[i] = 8'd0;
    end
    frame(MRD_HDR + MRD_BYTES);
    bad = 0;
/* the bytes read */
    for (i = 0; i < MRD_BYTES; i = i + 1)
    begin
        if (rx[MRD_HDR + i] !== xpat(ad - X_BASE + i))
        begin
            if (bad < LIST_MAX)
            begin
                $display("FAIL: MRD %h = %h, wanted %h", ad + i, rx[MRD_HDR + i], xpat(ad - X_BASE + i));
            end
            bad = bad + 1;
        end
    end
    stat(e);
    if (e)
    begin
        $display("FAIL: link error flag after the reads (a byte late)");
        errors = errors + 1;
    end
    $display("read back %0d bytes, %0d wrong", MRD_BYTES, bad);
    errors = errors + bad;
/* the picture */
    $display("video lines fetched %0d, wrong words %0d", lines_checked, line_errors);
    if (lines_checked == 0)
    begin
        $display("FAIL: no video line fetched");
        errors = errors + 1;
    end
    errors = errors + line_errors;
    $display("longest byte access %0d ns (the link brings a byte every 1000 ns)", (x_max * 2 * HSD));
    $display("SDRAM model errors: %0d", u_sdram.errors);
    errors = errors + u_sdram.errors;
    $display("%s", (errors == 0) ? "PASS" : "FAIL");
    $finish;
end

endmodule

`default_nettype wire
