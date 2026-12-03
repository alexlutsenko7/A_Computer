/* c64_system -- the Commodore 64 (PAL) without clocks/PLLs and pin buffers */
/* */
/* clk     31.510 MHz VIC-II dot4x clock (c64_pll c0): VIC-II (Kawari), CPU (T65), */
/* CIAs, SID, PLA, colour RAM, keyboard, video output */
/* clk_sd  94.531 MHz = 3 x clk, rising edges aligned (c64_pll c3): SDRAM controller, */
/* ROM loader, tape loader + ESP32 link, audio DAC, Bluetooth I2S */
/* pclk    VGA pixel clock: 39.80 MHz (60 Hz, m60 = 1) or 31.51 MHz (50 Hz), the frame */
/* buffer reader and the OSD (c64_fb.v, c64_video.v) */
/* */
/* Memory (SDRAM, 20-bit byte addresses): */
/* 0x00000-0x0FFFF  64 KB RAM (cleared to 0 after each ROM load, before the C64 starts) */
/* 0x10000          ROM image from this machine's ROM area in flash (rom_loader, 48 KB): 0x10000 header */
/* (byte 0 F3, byte 13 = 1: a 1541 ROM is included), 0x11000 CHAR (4 KB), */
/* 0x12000 BASIC (8 KB), 0x14000 KERNAL (8 KB), 0x18000 1541 DOS ROM */
/* (16 KB, also copied into the drive's block RAM while loading). */
/* The ROMs are not part of this design: the ESP32 installs them from */
/* the SD card (docs/PLAN.md). */
/* 0x30000-0x3FFFF  snapshot restore bank (the CPU's whole view in restore mode); its */
/* 0xD000-0xDFFF = the I/O shadow: every CPU write to $D000-$DFFF goes there */
/* too, register mirrors folded (VIC-II $D000-$D02E, SID $D400-$D418, */
/* colour RAM, CIA1 $DC00-$DC0F, CIA2 $DD00-$DD0F) */
/* 0x40000-0x9FFFF  frame buffers (c64_fb.v, 3 x 128 KB, 16-bit accesses) */
/* (snapshot port 0x20000-0x21FFF: the 1541 track buffer, not SDRAM) */
/* */
/* Bus: each half of the 0.985 MHz phi cycle (16 clk ticks, Kawari's phase[15:0]) */
/* has one owner: the VIC-II while aec = 0 (always in phi1, in phi2 when it */
/* stole the cycle), else the CPU. */
/* tick 2   the CPU's address goes to the SDRAM (CPU halves) */
/* tick 3   the VIC-II's address goes to the SDRAM and the colour RAM (Kawari computes */
/* the address of a half in the clock edge that starts tick 2: taken at tick 2 */
/* it would still be the previous one). One access per half, done by tick ~11 */
/* (worst case with a refresh about 7 ticks after the request). */
/* tick 4-12 the frame buffer may start an SDRAM access when no bus access waits (one */
/* started at tick 12 is done before the next half's tick 2) */
/* tick 12  CPU half: CIA phi2_n (reads/writes), SID and colour RAM writes, */
/* 6510 port writes */
/* tick 15  CPU half: CPU clock enable (T65 takes DI, starts the next cycle); */
/* SID 1 MHz enable */
/* tick 0   (next half) the VIC-II takes dbi (Kawari DATA_DAV); a CPU write */
/* to a VIC-II register is taken here too */
/* The CPU's outputs are latched at tick 2 of phi1 (cb_*), so address, data and */
/* R/W stay put for the whole phi2 half and the VIC-II's write at its tick 0. */
/* RDY = BA (T65 stops on reads only, as the 6510). */
/* */
/* Turbo (while the cassette or 1541 motor runs and the ESP32 allows it, MCTL[2] = F6): */
/* the CPU starts a cycle at tick 6 or 14 of either half (every 8 ticks: up to 3.94 MHz) */
/* through its own SDRAM port: latch at L, request at L+1, data checked at L+6 (else at the */
/* next check tick), clock enable one tick later. A cycle that addresses the VIC-II, SID */
/* or colour RAM is done in the next normal phi2 slot instead. The CIAs get phi2_p / phi2_n */
/* once per CPU cycle and the 1541 one drive cycle per 0.985 C64 cycles (c1541 turbo), so */
/* tape timing, the serial bus and fast loaders scale with the CPU; the VIC-II, the SID */
/* and the TOD clock keep the real time. RDY is not used (the VIC-II has its own SDRAM */
/* slots). While the 1541's track buffer is being refilled (head on another track), no */
/* cycle starts: the C64 and the drive pause together. */
/* */
/* Resets: por_n (power-up: keyboard), rst_n (C64: CPU, CIAs, SID, port; + KEY0), */
/* rst_sd_n (clk_sd: SDRAM, ROM loader, tape loader; + KEY0). The */
/* VIC-II resets itself at power-up only (as the real chip, it has no reset pin). */
`default_nettype none

module c64_system #(
    parameter integer CLK_HZ      = 31510000,
/* SDRAM timing (94.531 MHz, rounded up) */
    parameter integer SD_MHZ      = 95,
    parameter integer FLASH_DIV   = 4,
    parameter integer KBD_WAIT_MS = 1500,
/* OSD font: Spleen 8x16, shared with the menu */
    parameter         FONT_HEX    = "../../AMenu/ep4_ce15/rtl/menu_font.hex"
)(
    input  wire        clk,
/* synchronous to clk */
    input  wire        por_n,
/* synchronous to clk */
    input  wire        rst_n,
    input  wire        clk_sd,
/* synchronous to clk_sd */
    input  wire        rst_sd_n,

/* board inputs (asynchronous) */
    input  wire        kbd_rx,
/* DB9-1: fire, up, down, left, right (active low) */
    input  wire [4:0]  joy1_n,
/* DB9-2 */
    input  wire [4:0]  joy2_n,
`ifdef CYCLONE10LP
/* pad board on header U7 (10CL025): {C, B, Right, Left, Down, Up} per pad, active low; the select lines */
    input  wire [5:0]  pad1_n,
    input  wire [5:0]  pad2_n,
    output wire        pad1_sel,
    output wire        pad2_sel,
`endif

/* SDRAM pins (the top level does the DQ tri-state) */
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
    input  wire [15:0] sd_dq_i,

/* Ctrl+Alt+Del (clk domain) */
    output wire        kbd_cad,
/* toggles on F8 (clk domain, power-up reset only) */
    output wire        kbd_f8,

/* flash (flash_if) */
    output wire        f_dclk,
    output wire        f_ncs,
    output wire        f_mosi,
    input  wire        f_miso,

/* VGA (pclk; the top level switches it between the two modes with prst_n = 0) */
    input  wire        pclk,
/* synchronous to pclk */
    input  wire        prst_n,
/* 1 = 800 x 600 @ 60 Hz, 0 = 50 Hz */
    input  wire        m60,
    output wire [3:0]  vga_r,
    output wire [3:0]  vga_g,
    output wire [3:0]  vga_b,
    output wire        vga_hs,
    output wire        vga_vs,

/* audio, ESP32 */
/* SID, sigma-delta */
    output wire        audio,
    input  wire        bt_bclk,
    input  wire        bt_lrck,
    output wire        bt_data,
    output wire        bt_tx,
    input  wire        bt_rx,
    input  wire        esp_sck,
    input  wire        esp_mosi,
    input  wire        esp_cs_n,
    output wire        esp_miso,
    output wire        esp_irq,

/* active low: on = 1541 LED; fast blink = C64 ROMs missing in flash */
    output reg         led,
/* the C64 is out of reset (clk domain) */
    output wire        c64_run
);

/* SDRAM bank (128 KB units) of the first frame buffer */
localparam [2:0] FB_BANK0 = 3'd2;
/* snapshot command: memory write */
localparam [3:0] SNAP_MWR = 4'd2;
/* address block Dxxx: I/O or character ROM */
localparam [3:0] BLK_IO = 4'hD;
/* address block Axxx: BASIC ROM */
localparam [3:0] BLK_BASIC_LO = 4'hA;
/* address block Bxxx: BASIC ROM */
localparam [3:0] BLK_BASIC_HI = 4'hB;
/* address block Exxx: KERNAL ROM (with Fxxx) */
localparam [3:0] BLK_KERNAL = 4'hE;
/* I/O block DCxx: CIA 1 */
localparam [3:0] IO_CIA1 = 4'hC;
/* I/O block DDxx: CIA 2 */
localparam [3:0] IO_CIA2 = 4'hD;
/* opcode RTI */
localparam [7:0] OP_RTI = 8'h40;
/* SDRAM address of the ROM image's byte that tells whether a 1541 ROM follows */
localparam [17:0] ROM_FLAG_ADDR = 18'h1000D;
/* last track of a disk */
localparam [5:0] TRACK_MAX = 6'd35;
/* columns / rows of the key matrix */
localparam integer MATRIX_LINES = 8;
/* DDS step of the Bluetooth audio's sample clock enable */
localparam [32:0] BT_DDS_STEP = 33'd161151148;
/* track buffer access: the step at which the byte is there */
localparam [1:0] TB_DONE = 2'd2;

/* SDRAM controller (clk_sd), shared by the ROM loader (first) and the bus bridge */
wire        ld_req, ld_we, ld_done, bad_image;
/* the ROMs are in SDRAM; then the RAM is cleared (ld_done) */
wire        ld_rom_done;
/* the loader's / the RAM clear's SDRAM port */
wire        lc_req;
wire [17:0] lc_addr;
wire [7:0]  lc_din;
/* the loader's address and data; the RAM's read data */
wire [17:0] ld_addr;
wire [7:0]  ld_din;
wire [7:0]  ram_dout;
/* its answers */
wire        ram_ack, ram_ready;

/* Bus side (clk domain): the VIC-II's reads toggle m_req_tgl with m_addr held until the */
/* next request; data in m_dout. The CPU has its own port: c_req_tgl with c_we/c_addr/c_din */
/* held until c_ack_tgl follows (c_done), read data in c_dout. */
/* Snapshot port side (clk_sd, tape_loader / ESP32 link): one memory access at a time. */
/* The arbiter serves the bus first; a snapshot access only starts while no bus */
/* request waits, so a bus access is delayed by one snapshot access at most */
/* (~6 clk_sd = 2 ticks: still done long before the data is taken). */
reg         m_req_tgl, m_we;
reg  [17:0] m_addr;
reg  [7:0]  m_din;
/* the VIC-II's request as seen last, one waiting; its read data */
reg         m_rq_d, bus_pend;
reg  [7:0]  m_dout;
reg         c_req_tgl, c_we;
/* the CPU's request: address, data */
reg  [17:0] c_addr;
reg  [7:0]  c_din;
reg         c_rq_d, c_pend, c_ack_tgl;
/* its read data; the snapshot port */
reg  [7:0]  c_dout;

wire        snap_req, snap_freeze;
wire [3:0]  snap_cmd;
/* its address and data */
wire [17:0] snap_addr;
wire [31:0] snap_wdata;
/* snapshot CTL: frame buffer hold (screenshot) */
reg         fb_hold;
wire [1:0]  fb_newest;
/* screenshot: frame buffer read, no freeze needed */
wire        fb_rd = fb_hold && snap_cmd == 4'd1;
/* the byte in the newest frame buffer */
wire [19:0] fb_a  = {FB_BANK0 + {1'b0, fb_newest}, snap_addr[16:0]};
reg  [31:0] snap_rdata;
reg         snap_ack;
/* snapshot memory access waiting */
reg         sm_pend;
/* an access runs; it is the VIC-II's / CPU's / frame buffer's */
reg         a_busy, a_bus, a_cpu, a_fb;
reg         a_we;
reg  [19:0] a_addr;
/* data, low and high byte; the request */
reg  [7:0]  a_din, a_dhi;
reg         a_req;

/* frame buffer port (c64_fb) and its time slot (fb_ok: ticks 4-12, from clk) */
wire        fb_req, fb_we;
wire [19:0] fb_addr;
wire [15:0] fb_wdata, ram_dout_w;
/* the frame buffer may have the SDRAM now; its acknowledge */
reg         fb_ok;
wire        fb_ack = a_busy && a_fb && ram_ack;

always @(posedge clk_sd or negedge rst_sd_n)
/* at reset */
    if (!rst_sd_n)
    begin
        m_rq_d   <= 1'b0;
        bus_pend <= 1'b0;
/* no data, no CPU request */
        m_dout   <= 8'hFF;
        c_rq_d   <= 1'b0;
        c_pend   <= 1'b0;
/* no acknowledge */
        c_ack_tgl <= 1'b0;
        c_dout   <= 8'hFF;
        a_busy   <= 1'b0;
/* no owner */
        a_bus    <= 1'b0;
        a_cpu    <= 1'b0;
        a_fb     <= 1'b0;
/* no write */
        a_we     <= 1'b0;
        a_addr   <= 20'd0;
        a_din    <= 8'd0;
/* no request */
        a_dhi    <= 8'd0;
        a_req    <= 1'b0;
    end
    else
    begin
        m_rq_d <= m_req_tgl;
/* the CPU's request as seen last; the request lasts one clock */
        c_rq_d <= c_req_tgl;
        a_req  <= 1'b0;
/* none kept from the ROM load */
        if (m_req_tgl != m_rq_d && ld_done)
        begin
            bus_pend <= 1'b1;
        end
        if (c_req_tgl != c_rq_d && ld_done)
        begin
/* a CPU request waits */
            c_pend   <= 1'b1;
        end
        if (!a_busy && ld_done)
        begin
            if (bus_pend || m_req_tgl != m_rq_d)
            begin
/* the VIC-II's read (or the bus's write) goes first */
                a_busy   <= 1'b1;
                a_bus    <= 1'b1;
                a_cpu    <= 1'b0;
/* a byte access */
                a_fb     <= 1'b0;
                a_req    <= 1'b1;
                a_we     <= m_we;
/* address and data */
                a_addr   <= {2'b00, m_addr};
                a_din    <= m_din;
                bus_pend <= 1'b0;
            end
/* the CPU's access */
            else if (c_pend || c_req_tgl != c_rq_d)
            begin
                a_busy   <= 1'b1;
                a_bus    <= 1'b0;
/* its owner flags */
                a_cpu    <= 1'b1;
                a_fb     <= 1'b0;
                a_req    <= 1'b1;
/* write, address, data */
                a_we     <= c_we;
                a_addr   <= {2'b00, c_addr};
                a_din    <= c_din;
/* taken; the frame buffer's access */
                c_pend   <= 1'b0;
            end
            else if (fb_req && fb_ok)
            begin
                a_busy <= 1'b1;
/* its owner flags */
                a_bus  <= 1'b0;
                a_cpu  <= 1'b0;
                a_fb   <= 1'b1;
/* write and address */
                a_req  <= 1'b1;
                a_we   <= fb_we;
                a_addr <= fb_addr;
/* the data word */
                a_din  <= fb_wdata[7:0];
                a_dhi  <= fb_wdata[15:8];
            end
            else if (sm_pend)
            begin
/* the snapshot port's access */
                a_busy <= 1'b1;
                a_bus  <= 1'b0;
                a_cpu  <= 1'b0;
/* a byte read or write */
                a_fb   <= 1'b0;
                a_req  <= 1'b1;
                a_we   <= snap_cmd == SNAP_MWR;
/* the address: the frame buffer's for a screenshot */
                a_addr <= fb_rd ? fb_a : {2'b00, snap_addr};
                a_din  <= snap_wdata[7:0];
            end
        end
        else if (a_busy && ram_ack)
        begin
/* the access ends: the VIC-II's byte */
            a_busy <= 1'b0;
            if (a_bus && !a_we)
            begin
                m_dout <= ram_dout;
            end
/* the CPU's byte */
            if (a_cpu)
            begin
                if (!a_we)
                begin
                    c_dout <= ram_dout;
                end
/* acknowledged to the CPU; the SDRAM controller */
                c_ack_tgl <= !c_ack_tgl;
            end
        end
    end

sdram_ram #(.ADDR_BITS(20), .CLK_MHZ(SD_MHZ)) u_ram (
    .clk      (clk_sd),
    .rst_n    (rst_sd_n),
    .req      (ld_done ? a_req  : lc_req),
    .we       (ld_done ? a_we   : ld_we),
    .addr     (ld_done ? a_addr : {2'b00, lc_addr}),
    .din      (ld_done ? a_din  : lc_din),
    .wide     (ld_done && a_fb),
    .din_hi   (a_dhi),
    .dout     (ram_dout),
    .dout_w   (ram_dout_w),
    .ack      (ram_ack),
    .ready    (ram_ready),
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

/* ROM reload (tape loader register 0x44, after the ESP32 installed new ROMs): the loader */
/* restarts, so ld_done falls and the C64 is held in reset until the ROMs are back (and the */
/* RAM is cleared) */
wire       l_reload;
reg  [3:0] rld_sr;
always @(posedge clk_sd or negedge rst_sd_n)
/* the loader's reset, held at a reload */
    if (!rst_sd_n)
    begin
        rld_sr <= 4'hF;
    end
    else
    begin
        rld_sr <= {rld_sr[2:0], !l_reload};
    end
/* released */
wire ld_rst_n = rst_sd_n & (&rld_sr);

/* flash pins: the ROM loader, or the ESP32's pass-through (tape loader register 0x40) */
wire ld_dclk, ld_ncs, ld_mosi;
wire fl_en, fl_ncs, fl_dclk, fl_mosi;
/* never while the loader reads */
wire fl_own = fl_en && ld_done;
assign f_dclk = fl_own ? fl_dclk : ld_dclk;
assign f_ncs  = fl_own ? fl_ncs  : ld_ncs;
/* the ROM loader */
assign f_mosi = fl_own ? fl_mosi : ld_mosi;

rom_loader #(.TAG(32'hA55A_24DB), .SD_BASE(18'h10000), .LEN(49152), .DIV(FLASH_DIV)) u_loader (
    .clk       (clk_sd),
    .rst_n     (ld_rst_n),
    .f_dclk    (ld_dclk),
    .f_ncs     (ld_ncs),
    .f_mosi    (ld_mosi),
    .f_miso    (f_miso),
    .sd_req    (ld_req),
    .sd_we     (ld_we),
    .sd_addr   (ld_addr),
    .sd_din    (ld_din),
    .sd_ack    (ram_ack & !ld_rom_done),
    .done      (ld_rom_done),
    .bad_image (bad_image)
);

/* RAM clear (after the ROM load, so at every start: menu, KEY0, ROM reload): the 64 KB RAM */
/* keeps its contents in SDRAM through a reconfiguration and even a short power-off. A */
/* game's reset protection ("CBM80" at $8004) would otherwise catch every new start. */
reg  [15:0] clr_a;
reg         clr_req, clr_wait;
reg         ld_clr_done;
/* the RAM clear after the ROM load */
always @(posedge clk_sd or negedge ld_rst_n)
    if (!ld_rst_n)
    begin
        clr_a       <= 16'd0;
/* nothing running */
        clr_req     <= 1'b0;
        clr_wait    <= 1'b0;
        ld_clr_done <= 1'b0;
    end
    else
    begin
/* one byte per request */
        clr_req <= 1'b0;
        if (ld_rom_done && !ld_clr_done)
        begin
            if (!clr_wait)
            begin
/* the next byte is cleared */
                clr_req  <= 1'b1;
                clr_wait <= 1'b1;
            end
            else if (ram_ack)
            begin
/* acknowledged: the next address */
                clr_wait <= 1'b0;
                clr_a    <= clr_a + 16'd1;
                if (&clr_a)
                begin
/* all 64 KB cleared */
                    ld_clr_done <= 1'b1;
                end
            end
        end
    end
assign ld_done = ld_clr_done;

/* the loader's / the clear's SDRAM requests (until ld_done) */
assign lc_req  = ld_rom_done ? clr_req : ld_req;
assign lc_addr = ld_rom_done ? {2'b00, clr_a} : ld_addr;
assign lc_din  = ld_rom_done ? 8'h00 : ld_din;

/* Keyboard (power-up reset only); the CPU waits for the ROMs and the first keyboard */
/* packet (at most KBD_WAIT_MS) */
wire [63:0] kb_keys;
wire [17:0] lkeys;
wire [31:0] kb_raw;
/* RESTORE, a packet seen, F1; the OSD state */
wire        kb_restore, kb_seen, kb_f1;
wire        l_osd_on, l_osd_full;

c64_keyboard #(.CLK_HZ(CLK_HZ)) u_kbd (
    .clk     (clk),
    .rst_n   (por_n),
    .rx      (kbd_rx),
    .block   (l_osd_on & l_osd_full),
    .keys    (kb_keys),
    .restore (kb_restore),
    .lkeys   (lkeys),
    .f1      (kb_f1),
    .f8_tgl  (kbd_f8),
    .cad     (kbd_cad),
    .seen    (kb_seen),
    .raw     (kb_raw)
);

/* 10CL025: the four joysticks (DB9 1 / 2, pad board 1 / 2) move in the ESP32's screens (osd_joy.v) */
`ifdef CYCLONE10LP
wire [11:0] u7_btn1, u7_btn2;
wire        u7_md1, u7_md2;
wire [17:0] jkeys;
/* the pad board's pads */
md_pads #(.CLK_HZ(CLK_HZ)) u_pads (
    .clk    (clk),
    .rst_n  (por_n),
    .pad1_n (pad1_n),
    .pad2_n (pad2_n),
    .sel1   (pad1_sel),
    .sel2   (pad2_sel),
    .btn1   (u7_btn1),
    .btn2   (u7_btn2),
    .md1    (u7_md1),
    .md2    (u7_md2),
    .six1   (),
    .six2   ()
);
/* all four as loader keys while the OSD is open */
osd_joy u_osdjoy (
    .clk    (clk),
    .osd_on (l_osd_on),
    .joy1_n ({joy1_n[4], joy1_n[0], joy1_n[1], joy1_n[2], joy1_n[3]}),
    .joy2_n ({joy2_n[4], joy2_n[0], joy2_n[1], joy2_n[2], joy2_n[3]}),
    .pad1   (u7_btn1),
    .pad2   (u7_btn2),
    .md1    (u7_md1),
    .md2    (u7_md2),
    .keys   (jkeys)
);
`else
/* the EP4CE15 board: the keyboard alone */
wire [17:0] jkeys = 18'd0;
`endif

/* the machine waits for the keyboard, with a limit */
localparam integer KBD_WAIT = KBD_WAIT_MS * (CLK_HZ / 1000);
reg [31:0] kbd_cnt;
reg        kbd_ready;
/* at reset */
always @(posedge clk or negedge por_n)
    if (!por_n)
    begin
        kbd_cnt   <= 32'd0;
/* ready */
        kbd_ready <= 1'b0;
    end
    else if (kb_seen || kbd_cnt == KBD_WAIT)
    begin
        kbd_ready <= 1'b1;
    end
    else
    begin
/* the load's end in this domain */
        kbd_cnt <= kbd_cnt + 32'd1;
    end

reg [1:0] ld_done_s;
always @(posedge clk) ld_done_s <= {ld_done_s[0], ld_done};
/* the machine runs */
wire run = ld_done_s[1] & kbd_ready;
assign c64_run = run;

/* CPU, CIAs, SID and the 6510 port stay in reset until the ROMs are in SDRAM */
wire c64_rst_n = rst_n & run;

/* the CPU's bus, latched at tick 2 of phi1 (see the CPU section) */
reg  [15:0] cb_a;
reg  [7:0]  cb_do;
reg         cb_we;

/* VIC-II (Kawari) */
wire        clk_phi, aec, ba, vic_irq;
wire [15:0] phase;
wire [13:0] vic_addr;
/* the VIC-II's data bus */
wire [7:0]  vic_dbo;
wire [11:0] vic_dbi;
wire        vic_ce_n, vic_rw, vic_lp;
/* its pixel and position */
wire [3:0]  k_pixel;
wire [9:0]  k_rx;
wire [8:0]  k_rline;

/* the VIC-II */
vicii u_vic (
/* chip 6569R3 (PAL) */
    .standard_sw    (1'b0),
    .ext_rst        (!por_n),
    .rst            (),
    .clk_dot4x      (clk),
    .clk_phi        (clk_phi),
/* luma/chroma only (not built) */
    .clk_col16x     (1'b0),
    .clk_col16x_4tm (1'b0),
    .ado            (),
    .vic_addr       (vic_addr),
    .phase          (phase),
    .pixel          (k_pixel),
    .raster_x_o     (k_rx),
    .raster_line_o  (k_rline),
    .adi            (cb_a[5:0]),
    .dbo            (vic_dbo),
    .dbi            (vic_dbi),
    .ce             (vic_ce_n),
    .rw             (vic_rw),
    .irq            (vic_irq),
    .lp             (vic_lp),
    .aec            (aec),
    .ba_d2          (ba),
    .ras            (),
    .cas            (),
    .ls245_data_dir (),
    .ls245_addr_dir (),
    .vic_write_db   (),
    .vic_write_ab   (),
    .rw_ctl         (),
    .chip           ()
);

wire t2  = phase[2];
wire t3  = phase[3];
wire t12 = phase[12];
/* tick 15, the last of a half cycle */
wire t15 = phase[15];

/* the CPU's timing now (changes between cycles only) */
reg         turbo;
/* turbo: a cycle is latched in cb_* and not yet done */
reg         t_busy;
/* snapshot restore mode (see the PLA) */
reg         rmode;
/* snapshot: CPU-only reset */
reg         cpu_rst;
/* clk_sd, snapshot CTL: restore mode request (rising edge), CPU reset */
reg         s_rm, s_rst;

/* registered: ticks 4-12; turbo: ticks 4-5 and 9-12 (between the VIC-II's access at tick 3 and */
/* the CPU's at 7 and 15) */
always @(posedge clk) fb_ok <= turbo ? (phase[3] || phase[4] || (|phase[11:8])) : |phase[11:3];

/* CPU (T65 as 6510) and its latched bus */
wire [23:0] cpu_a_full;
wire [7:0]  cpu_do;
wire        cpu_rw_n;
/* the CPU's data in; interrupts */
reg  [7:0]  cpu_di;
wire        cia1_irq_n, cia2_irq_n;
wire        cpu_sync;
/* its registers for a snapshot */
wire [63:0] cpu_regs;

/* Snapshot freeze (ESP32): the CPU stops before an opcode fetch (Sync), so its */
/* registers are an instruction boundary; while frozen the CPU half cycles are idle */
/* (no CPU bus access) and the snapshot port uses the SDRAM. The tape recorder's */
/* hold stops the CPU the same way. */
reg  [1:0]  frz_s;
reg         frz_q;
wire        l_hold;
/* the freeze */
always @(posedge clk or negedge c64_rst_n)
    if (!c64_rst_n)
    begin
        frz_s <= 2'b00;
/* not frozen */
        frz_q <= 1'b0;
    end
    else
    begin
        frz_s <= {frz_s[0], snap_freeze | l_hold};
        if (clk_phi && t15)
        begin
/* released */
            if (!frz_s[1])
            begin
                frz_q <= 1'b0;
            end
            else if (cpu_sync && !t_busy)
            begin
/* frozen */
                frz_q <= 1'b1;
            end
        end
    end
/* the opcode fetch cycle (Sync) that meets a freeze request is not completed: the CPU */
/* stops before it, so PC points at the next instruction */
wire        frz_now = frz_q || (frz_s[1] && cpu_sync);

/* Turbo cycle control (see the header) */
/* turbo: the clock after the latch (request, phi2_p) */
reg         t_go;
/* turbo: the clock enable of a fast cycle */
reg         t_rdy;
/* turbo: the latched slow cycle uses this phi cycle's phi2 */
reg         sl_act;
wire        t_allow, drv_wait;
wire        c_done  = c_ack_tgl == c_req_tgl;
/* the latched cycle addresses the VIC-II, SID or colour RAM */
wire        t_slow;
/* CPU half with the CPU on the bus (normal slot) */
reg         cpu_cyc;
wire        t_lat   = turbo && (phase[6] || phase[14]) && !t_busy && !frz_now && !drv_wait && c64_rst_n;
wire        t_chk   = turbo && (phase[12] || phase[4]) && t_busy && !t_go && !t_slow && c_done;

/* the CPU's clock enable */
wire        cpu_ce  = turbo ? (t_rdy || (sl_act && cpu_cyc && t15))
                            : (clk_phi && t15 && !frz_now);
/* CIA enables: phi2_p at tick 0 of the CPU half, phi2_n at tick 12 (frozen / held: the CIAs */
/* stop with the CPU, so their timers stay in step with it: the KERNAL's tape writing is */
/* timed by CIA timer interrupts). Turbo: phi2_p after the latch, phi2_n with the data. */
wire        cia_p   = turbo ? t_go : (clk_phi && phase[0] && run && !frz_q);
/* turbo phi2_n of a fast cycle */
wire        cyc_n_t = t_chk;
wire        cia_n   = turbo ? (cyc_n_t || (sl_act && cpu_cyc && t12)) : (clk_phi && t12 && run && !frz_q);

T65 u_cpu (
    .Mode    (2'b00),
    .BCD_en  (1'b1),
    .Res_n   (c64_rst_n && !cpu_rst),
    .Enable  (cpu_ce),
    .Clk     (clk),
    .Rdy     (turbo || ba),
    .Abort_n (1'b1),
    .IRQ_n   (!vic_irq && cia1_irq_n),
    .NMI_n   (cia2_irq_n && !kb_restore),
    .SO_n    (1'b1),
    .R_W_n   (cpu_rw_n),
    .Sync    (cpu_sync),
    .EF      (),
    .MF      (),
    .XF      (),
    .ML_n    (),
    .VP_n    (),
    .VDA     (),
    .VPA     (),
    .A       (cpu_a_full),
    .DI      (cpu_di),
    .DO      (cpu_do),
    .Regs    (cpu_regs),
    .DEBUG   (),
    .NMI_ack ()
);

/* the CPU's bus, latched for the whole cycle */
always @(posedge clk or negedge c64_rst_n)
    if (!c64_rst_n)
    begin
        cb_a  <= 16'hFFFF;
/* no write */
        cb_do <= 8'hFF;
        cb_we <= 1'b0;
    end
    else if (turbo ? t_lat : (!clk_phi && t2))
    begin
/* address, data, write */
        cb_a  <= cpu_a_full[15:0];
        cb_do <= cpu_do;
        cb_we <= !cpu_rw_n;
    end

/* 6510 I/O port ($00 direction, $01 data): bits 0-2 LORAM/HIRAM/CHAREN (pulled up */
/* as inputs), 3 cassette write, 4 cassette sense (input, 0 = PLAY pressed), */
/* 5 cassette motor (0 = on), 6-7 read 0 */
reg  [7:0] p_ddr, p_dat;
/* 0 = a tape is playing */
wire       cass_sense;
wire [7:0] p_in  = {2'b00, 1'b0, cass_sense, 1'b1, 3'b111};
wire [7:0] p_pin = (p_dat & p_ddr) | (p_in & ~p_ddr);
/* the 6510 port's lines */
wire       loram = p_pin[0], hiram = p_pin[1], charen = p_pin[2];
wire       cass_write = p_pin[3];
wire       cass_motor = !p_pin[5] && p_ddr[5];

/* PLA: CPU address decode (no cartridge: GAME = EXROM = 1) */
/* Restore mode (snapshot load, rmode): the CPU sees the restore bank (SDRAM 0x30000+) everywhere */
/* except $D000-$DFFF, which is I/O whatever the port says. */
wire [3:0] hi_n   = cb_a[15:12];
wire       io_vis = hi_n == BLK_IO && (rmode || ((loram | hiram) && charen));
wire       chr_vis = !rmode && hi_n == BLK_IO && (loram | hiram) && !charen;
/* the ROMs that show at this address */
wire       bas_vis = !rmode && (hi_n == BLK_BASIC_LO || hi_n == BLK_BASIC_HI) && loram && hiram;
wire       ker_vis = !rmode && (hi_n == BLK_KERNAL || hi_n == 4'hF) && hiram;
wire [3:0] io_blk = cb_a[11:8];
/* D000-D3FF */
wire       sel_vic  = io_vis && io_blk[3:2] == 2'b00;
/* D400-D7FF */
wire       sel_sid  = io_vis && io_blk[3:2] == 2'b01;
/* D800-DBFF */
wire       sel_cram = io_vis && io_blk[3:2] == 2'b10;
wire       sel_cia1 = io_vis && io_blk == IO_CIA1;
wire       sel_cia2 = io_vis && io_blk == IO_CIA2;
/* $00 / $01 (RAM written as well) */
wire       sel_port = cb_a[15:1] == 15'd0;

/* I/O writes also go to the shadow (0x3D000+), with the register mirrors folded */
wire        sh_wr     = io_vis && cb_we;
wire [15:0] io_sh     = sel_vic  ? {cb_a[15:10], 4'd0, cb_a[5:0]} :
                        sel_sid  ? {cb_a[15:10], 5'd0, cb_a[4:0]} :
                        (sel_cia1 || sel_cia2) ? {cb_a[15:8], 4'd0, cb_a[3:0]} : cb_a;
/* I/O shadow */
wire [17:0] cpu_mem_a = sh_wr               ? {2'b11, io_sh} :
/* restore bank */
                        rmode               ? {2'b11, cb_a} :
/* 0x11000 CHAR */
                        (!cb_we && chr_vis) ? {6'b010001, cb_a[11:0]} :
/* 0x12000 BASIC */
                        (!cb_we && bas_vis) ? {5'b01001, cb_a[12:0]} :
/* 0x14000 KERNAL */
                        (!cb_we && ker_vis) ? {5'b01010, cb_a[12:0]} :
/* RAM */
                                              {2'b00, cb_a};
/* the read data come from SDRAM */
wire        cpu_mem   = !io_vis;
/* an SDRAM access */
wire        cpu_req   = cpu_mem || sh_wr;

assign t_slow   = sel_vic || sel_sid || sel_cram;
assign vic_ce_n = !(sel_vic && (!turbo || sl_act));
/* the VIC-II sees a read */
assign vic_rw   = !cb_we;

/* VIC-II memory view: 16 KB bank from CIA2 port A bits 1:0 (inverted); the CHAR */
/* ROM shows at 0x1000-0x1FFF of banks 0 and 2 */
wire [7:0]  cia2_pa_out;
/* CIA2's port register gets its value at the CIA's first phi2 after a reset: until then */
/* the pins are pulled up (bank 0, no serial line pulled low), as on the real board */
reg         c2_ok;
wire [7:0]  c2_pa   = c2_ok ? cia2_pa_out : 8'hFF;
wire [1:0]  vbank   = ~c2_pa[1:0];
/* the character ROM in the VIC-II's view; its SDRAM address */
wire        vic_chr = !vbank[0] && vic_addr[13:12] == 2'b01;
wire [17:0] vic_mem_a = vic_chr ? {6'b010001, vic_addr[11:0]} : {2'b00, vbank, vic_addr};

/* Bus cycle: SDRAM access at tick 2 of each half for its owner */
/* this half belongs to the VIC-II (from tick 2 to tick 2 of the next) */
reg        own_vic;
reg  [9:0] cram_ra;
/* last byte the VIC-II read (open bus) */
reg  [7:0] vic_last;

/* power-up only: the VIC-II keeps running through resets */
always @(posedge clk or negedge por_n)
    if (!por_n)
    begin
        m_req_tgl <= 1'b0;
/* at reset: no request */
        m_we      <= 1'b0;
        m_addr    <= 18'd0;
        m_din     <= 8'd0;
/* the VIC-II owns the bus */
        own_vic   <= 1'b1;
        cpu_cyc   <= 1'b0;
        cram_ra   <= 10'd0;
/* no CPU request */
        c_req_tgl <= 1'b0;
        c_we      <= 1'b0;
        c_addr    <= 18'd0;
/* no data */
        c_din     <= 8'd0;
    end
    else
    begin
        if (t2)
        begin
            own_vic <= !aec;
/* a cycle the CPU owns; the colour RAM's address */
            cpu_cyc <= aec && clk_phi && c64_rst_n && !frz_q && (!turbo || sl_act);
            if (aec)
            begin
                cram_ra <= cb_a[9:0];
            end
/* CPU read / write */
            if (aec && clk_phi && c64_rst_n && !frz_q && cpu_req && (!turbo || sl_act))
            begin
                c_we      <= cb_we;
                c_addr    <= cpu_mem_a;
/* its data; the request */
                c_din     <= cb_do;
                c_req_tgl <= !c_req_tgl;
            end
/* VIC-II read: its address is new from tick 2 on */
        end
        else if (t3 && own_vic)
        begin
            cram_ra   <= vic_addr[9:0];
            m_we      <= 1'b0;
/* the VIC-II's address; the request */
            m_addr    <= vic_mem_a;
            m_req_tgl <= !m_req_tgl;
        end
/* turbo: the request right after the latch */
        if (t_go && cpu_req && !t_slow)
        begin
            c_we      <= cb_we;
            c_addr    <= cpu_mem_a;
/* its data; the request */
            c_din     <= cb_do;
            c_req_tgl <= !c_req_tgl;
        end
    end

/* Snapshot restore mode: on with the rising edge of CTL[0] (the ESP32 resets the CPU, whose */
/* vector and restore program come from the restore bank); off at the first opcode fetch */
/* after an RTI, before its memory access (the CPU then runs on in the restored state) */
reg  [2:0] rm_s;
reg  [1:0] rst_s;
reg        rti_seen;
/* the restore mode */
always @(posedge clk or negedge c64_rst_n)
    if (!c64_rst_n)
    begin
        rmode    <= 1'b0;
/* no CPU reset */
        cpu_rst  <= 1'b0;
        rm_s     <= 3'b000;
        rst_s    <= 2'b00;
/* no RTI yet */
        rti_seen <= 1'b0;
    end
    else
    begin
        rm_s    <= {rm_s[1:0], s_rm};
        rst_s   <= {rst_s[0], s_rst};
/* the reset; the request's rising edge */
        cpu_rst <= rst_s[1];
        if (rm_s[2:1] == 2'b01)
        begin
            rmode    <= 1'b1;
/* a new restore */
            rti_seen <= 1'b0;
        end
        else if (rmode)
        begin
            if (cpu_ce && cpu_sync)
            begin
/* the opcode was an RTI */
                rti_seen <= cpu_di == OP_RTI;
            end
            if (!clk_phi && t2 && !turbo && cpu_sync && rti_seen)
            begin
                rmode    <= 1'b0;
/* done */
                rti_seen <= 1'b0;
            end
        end
    end

/* Turbo state. The mode changes at tick 1 of phi1, between two cycles. */
reg [1:0] tw_s;
always @(posedge clk or negedge c64_rst_n)
    if (!c64_rst_n)
    begin
/* at reset: normal speed */
        turbo  <= 1'b0;
        t_busy <= 1'b0;
        t_go   <= 1'b0;
/* nothing ready */
        t_rdy  <= 1'b0;
        sl_act <= 1'b0;
        tw_s   <= 2'b00;
    end
    else
    begin
/* turbo allowed, synchronised; the access steps */
        tw_s  <= {tw_s[0], t_allow};
        t_go  <= t_lat;
        t_rdy <= t_chk;
/* a turbo access runs */
        if (t_lat)
        begin
            t_busy <= 1'b1;
        end
/* sl_act stays on after the clock enable until phi1 tick 2: the VIC-II takes a CPU write */
/* at tick 0 of phi1, with its chip select still on (as cb_* stay put in the normal timing) */
        if (!clk_phi && t2)
        begin
            sl_act <= turbo && t_busy && t_slow;
        end
        if (cpu_ce && turbo)
        begin
/* done; the mode changes between two cycles */
            t_busy <= 1'b0;
        end
        if (!clk_phi && phase[1] && !t_busy)
        begin
            turbo <= tw_s[1];
        end
    end

/* VIC-II read data, kept as the open-bus value */
always @(posedge clk)
    if (phase[0] && own_vic)
    begin
        vic_last <= m_dout;
    end

/* Colour RAM (1K x 4): CPU writes at tick 12, read port follows the bus owner */
reg [3:0] cram [0:1023];
reg [3:0] cram_q;
wire      cram_we = cpu_cyc && t12 && sel_cram && cb_we;
/* the colour RAM */
always @(posedge clk)
begin
    if (cram_we)
    begin
        cram[cb_a[9:0]] <= cb_do[3:0];
    end
/* read registered; the VIC-II's data in */
    cram_q <= cram[cram_ra];
end

assign vic_dbi = {cram_q, own_vic ? m_dout : cb_do};

/* 6510 port writes */
always @(posedge clk or negedge c64_rst_n)
    if (!c64_rst_n)
    begin
        p_ddr <= 8'h00;
/* at reset: all inputs */
        p_dat <= 8'h00;
    end
    else if ((turbo ? cyc_n_t : cpu_cyc && t12) && sel_port && cb_we)
    begin
        if (cb_a[0])
        begin
/* the data register or the direction register */
            p_dat <= cb_do;
        end
        else
        begin
            p_ddr <= cb_do;
        end
    end

/* 1541 disk drive (device 8). Present when the ROM image has its DOS ROM (header */
/* byte 13 = 1); held in reset with the C64. The ESP32 inserts a .d64 and keeps the */
/* track under the head in the track buffer (tape loader MCTL / MSTAT / MCLR): */
/* MCTL  [0] disk inserted, [1] read only, [2] turbo allowed (F6), [13:8] track in the buffer, */
/* [23:16] id1, [31:24] id2 */
/* MSTAT [5:0] head track, [6] motor, [7] LED, [28:8] sectors written by the DOS (dirty) */
/* MCLR  [20:0] clear those dirty bits (after writing them to the .d64) */
/* before / in reset: no line pulled */
wire [7:0]  cia2_pa_out_w = c2_ok ? cia2_pa_out : 8'h00;
always @(posedge clk or negedge c64_rst_n)
    if (!c64_rst_n)
    begin
/* the second CIA runs from its first enable on */
        c2_ok <= 1'b0;
    end
    else if (cia_p)
    begin
        c2_ok <= 1'b1;
    end
/* the serial bus; the drive's registers in the loader */
wire        iec_clk, iec_data;
wire [31:0] l_mctl, l_mclr;
wire        l_mclr_we;
/* the image has a 1541 ROM */
reg         drv_rom;
/* 0x18000-0x1BFFF */
wire        rom_wr = ld_req && !ld_done && ld_addr[17:14] == 4'b0110;
always @(posedge clk_sd or negedge rst_sd_n)
    if (!rst_sd_n)
    begin
/* byte 0x1000D of the ROM image tells whether a 1541 ROM is there */
        drv_rom <= 1'b0;
    end
    else if (ld_req && !ld_done && ld_addr == ROM_FLAG_ADDR)
    begin
        drv_rom <= ld_din == 8'h01;
    end

/* the drive's control word in this domain */
reg  [31:0] mctl_s1, mctl_s;
reg  [1:0]  drom_s;
reg  [20:0] dclr;
/* the dirty-clear word */
reg  [2:0]  dclr_s;
reg  [20:0] dclr_d;
always @(posedge clk_sd)
/* kept */
    if (l_mclr_we)
    begin
        dclr_d <= l_mclr[20:0];
    end
reg         dclr_t;
/* a toggle carries it over */
always @(posedge clk_sd or negedge rst_sd_n)
    if (!rst_sd_n)
    begin
        dclr_t <= 1'b0;
    end
/* a new word */
    else if (l_mclr_we)
    begin
        dclr_t <= !dclr_t;
    end
always @(posedge clk)
begin
/* synchronisers */
    mctl_s1 <= l_mctl;
    mctl_s <= mctl_s1;
    drom_s  <= {drom_s[0], drv_rom};
/* the toggle */
    dclr_s  <= {dclr_s[1:0], dclr_t};
/* dclr_d is static by then */
    dclr    <= (dclr_s[2] != dclr_s[1]) ? dclr_d : 21'd0;
end

wire [5:0]  d_track;
wire        d_motor, d_led;
/* the dirty flags; the track buffer's port */
wire [20:0] d_dirty;
wire        tb_we;
wire [12:0] tb_a;
/* its data */
wire [7:0]  tb_d, tb_q;

/* turbo: MCTL[2] (ESP32, F6) and a motor running; the C64 waits while the ESP32 refills the */
/* track buffer for a new head position */
assign t_allow  = mctl_s[2] && (d_motor || cass_motor) && !rmode;
assign drv_wait = mctl_s[0] && d_motor && d_track >= 6'd1 && d_track <= TRACK_MAX && mctl_s[13:8] != d_track;

c1541 u_drive (
    .clk       (clk),
    .rst       (!(c64_rst_n && drom_s[1])),
    .turbo     (turbo),
    .c64_cyc   (cpu_ce),
    .c64_atn   (cia2_pa_out_w[3]),
    .c64_clk   (cia2_pa_out_w[4]),
    .c64_data  (cia2_pa_out_w[5]),
    .bus_clk   (iec_clk),
    .bus_data  (iec_data),
    .disk      (mctl_s[0]),
    .wprot     (mctl_s[1]),
    .loaded    (mctl_s[13:8]),
    .id1       (mctl_s[23:16]),
    .id2       (mctl_s[31:24]),
    .track     (d_track),
    .motor     (d_motor),
    .led       (d_led),
    .dirty     (d_dirty),
    .dirty_clr (dclr),
    .clk_sd    (clk_sd),
    .rom_wr    (rom_wr),
    .rom_a     (ld_addr[13:0]),
    .rom_d     (ld_din),
    .tb_we     (tb_we),
    .tb_a      (tb_a),
    .tb_d      (tb_d),
    .tb_q      (tb_q)
);

/* CIAs: phi2_p at tick 0 of the CPU half, phi2_n at tick 12; TOD 50 Hz */
wire [7:0] cia1_do, cia2_do, cia1_pa_out, cia1_pb_out, cia2_pb_out;
/* {CRB, CRA, 3'b0, IMR} (snapshots) */
wire [23:0] cia1_st, cia2_st;
reg  [7:0] cia1_pa_in, cia1_pb_in;
wire       cass_read;

/* the time-of-day clock: 50 Hz */
localparam integer TOD_HALF = CLK_HZ / 100;
reg [19:0] tod_cnt;
reg        tod;
/* half a period is over */
always @(posedge clk)
    if (tod_cnt == TOD_HALF - 1)
    begin
        tod_cnt <= 20'd0;
/* the level toggles */
        tod     <= !tod;
    end
    else
    begin
        tod_cnt <= tod_cnt + 20'd1;
    end

mos6526 u_cia1 (
    .mode    (1'b0),
    .clk     (clk),
    .phi2_p  (cia_p),
    .phi2_n  (cia_n),
    .res_n   (c64_rst_n),
    .cs_n    (!(sel_cia1 && (turbo ? t_busy : cpu_cyc))),
    .rw      (!cb_we),
    .rs      (cb_a[3:0]),
    .db_in   (cb_do),
    .db_out  (cia1_do),
    .pa_in   (cia1_pa_in),
    .pa_out  (cia1_pa_out),
    .pa_oe   (),
    .pb_in   (cia1_pb_in),
    .pb_out  (cia1_pb_out),
    .pb_oe   (),
    .flag_n  (cass_read),
    .pc_n    (),
    .tod     (tod),
    .sp_in   (1'b1),
    .sp_out  (),
    .cnt_in  (1'b1),
    .cnt_out (),
    .irq_n   (cia1_irq_n),
    .state   (cia1_st)
);

/* CIA2 port A: 1:0 VIC bank, 3 ATN out, 4 CLK out, 5 DATA out (1 = line pulled low, */
/* through the inverters), 6 CLK in, 7 DATA in (line levels, with the 1541's pulls). */
mos6526 u_cia2 (
    .mode    (1'b0),
    .clk     (clk),
    .phi2_p  (cia_p),
    .phi2_n  (cia_n),
    .res_n   (c64_rst_n),
    .cs_n    (!(sel_cia2 && (turbo ? t_busy : cpu_cyc))),
    .rw      (!cb_we),
    .rs      (cb_a[3:0]),
    .db_in   (cb_do),
    .db_out  (cia2_do),
    .pa_in   ({iec_data, iec_clk, cia2_pa_out[5:0]}),
    .pa_out  (cia2_pa_out),
    .pa_oe   (),
    .pb_in   (cia2_pb_out),
    .pb_out  (cia2_pb_out),
    .pb_oe   (),
    .flag_n  (1'b1),
    .pc_n    (),
    .tod     (tod),
    .sp_in   (1'b1),
    .sp_out  (),
    .cnt_in  (1'b1),
    .cnt_out (),
    .irq_n   (cia2_irq_n),
    .state   (cia2_st)
);

/* Keyboard matrix + joysticks on CIA1 (both directions, as the real wiring): */
/* port A = keyboard columns + control port 2, port B = rows + control port 1 */
/* Joystick bits (C64): 0 up, 1 down, 2 left, 3 right, 4 fire, active low. */
/* Mode (tape loader INTPOS[29:28], ESP32 F4 menu): 0 DB9-1 = port 2, DB9-2 = port 1; */
/* 1 swapped; 2 both on port 2. */
wire [1:0] joy_mode;
reg  [1:0] jm_s1, jm_s;
/* active low, C64 bit order */
reg  [4:0] j1_s1, j1, j2_s1, j2;
reg  [4:0] port1, port2;
always @(posedge clk)
begin
/* the joystick mode and the first joystick, synchronised */
    jm_s1 <= joy_mode;
    jm_s <= jm_s1;
    j1_s1 <= {joy1_n[4], joy1_n[0], joy1_n[1], joy1_n[2], joy1_n[3]};
/* the second joystick */
    j1 <= j1_s1;
    j2_s1 <= {joy2_n[4], joy2_n[0], joy2_n[1], joy2_n[2], joy2_n[3]};
    j2 <= j2_s1;
/* the ports by mode */
    case (jm_s)
        2'd1:
        begin
            port2 <= j2;
/* swapped */
            port1 <= j1;
        end
        2'd2:
        begin
            port2 <= j1 & j2;
/* both joysticks on port 2 */
            port1 <= 5'h1F;
        end
        default:
        begin
            port2 <= j1;
/* as on the C64: DB9-1 = port 2 */
            port1 <= j2;
        end
    endcase
end

integer ka, kb;
reg [7:0] pa_drv, pb_drv, pa_k, pb_k;
/* the port lines as the CIA and the joysticks drive them */
always @*
begin
    pa_drv = cia1_pa_out & {3'b111, port2};
    pb_drv = cia1_pb_out & {3'b111, port1};
/* no key by default */
    pa_k = 8'hFF;
    pb_k = 8'hFF;
    for (ka = 0; ka < MATRIX_LINES; ka = ka + 1)
    begin
/* a key held connects its column and row */
        for (kb = 0; kb < MATRIX_LINES; kb = kb + 1)
        begin
            if (kb_keys[8 * ka + kb])
            begin
                if (!pa_drv[ka])
                begin
/* a low row pulls the column, a low column the row */
                    pb_k[kb] = 1'b0;
                end
                if (!pb_drv[kb])
                begin
                    pa_k[ka] = 1'b0;
                end
            end
        end
    end
end

/* what the CIA reads */
always @(posedge clk)
begin
    cia1_pa_in <= pa_drv & pa_k;
    cia1_pb_in <= pb_drv & pb_k;
end

/* light pen = control port 1 fire */
assign vic_lp = cia1_pb_in[4];

/* SID (6581 or 8580, F5 / ESP32): register access at tick 12 of a CPU half, 1 MHz enable at tick 15 */
wire [7:0]  sid_do;
wire [17:0] sid_audio;
/* tape loader INTPOS[31] = 0 (reset): 6581; 1: 8580 (F5) */
wire        l_cont_on;
reg  [1:0]  sid_s;
always @(posedge clk) sid_s <= {sid_s[0], !l_cont_on};

/* the SID */
sid_top #(.MULTI_FILTERS(0), .DUAL(0)) u_sid (
    .reset       (!c64_rst_n),
    .clk         (clk),
    .ce_1m       (clk_phi && t15 && !frz_q),
    .cs          (sel_sid && cpu_cyc && t12),
    .we          (cb_we),
    .addr        (cb_a[4:0]),
    .data_in     (cb_do),
    .data_out    (sid_do),
    .fc_offset_l (13'd0),
    .pot_x_l     (8'hFF),
    .pot_y_l     (8'hFF),
    .ext_in_l    (18'd0),
    .audio_l     (sid_audio),
    .fc_offset_r (13'd0),
    .pot_x_r     (8'hFF),
    .pot_y_r     (8'hFF),
    .ext_in_r    (18'd0),
    .audio_r     (),
    .filter_en   (1'b1),
    .mode        (sid_s[1]),
    .cfg         (2'b00),
    .ld_clk      (clk),
    .ld_addr     (12'd0),
    .ld_data     (16'd0),
    .ld_wr       (1'b0)
);

/* CPU read data (taken by the T65 at tick 15) */
always @*
begin
    if (sel_port)
    begin
        cpu_di = cb_a[0] ? p_pin : p_ddr;
    end
/* memory */
    else if (cpu_mem)
    begin
        cpu_di = c_dout;
    end
    else if (sel_vic)
    begin
/* the VIC-II; the SID */
        cpu_di = vic_dbo;
    end
    else if (sel_sid)
    begin
        cpu_di = sid_do;
    end
/* the colour RAM: four bits, the rest floats */
    else if (sel_cram)
    begin
        cpu_di = {vic_last[7:4], cram_q};
    end
    else if (sel_cia1)
    begin
/* the CIAs */
        cpu_di = cia1_do;
    end
    else if (sel_cia2)
    begin
        cpu_di = cia2_do;
    end
/* DE00-DFFF: open bus */
    else
    begin
        cpu_di = vic_last;
    end
end

/* Audio: SID -> sigma-delta pin and Bluetooth I2S (both at clk_sd) */
reg [9:0]  snd;
/* signed -> unsigned */
always @(posedge clk_sd) snd <= {~sid_audio[17], sid_audio[16:8]};

sd_dac #(.W(10)) u_dac (
    .clk   (clk_sd),
    .rst_n (rst_sd_n),
    .din   (snd),
    .dout  (audio)
);

/* bt_i2s low-passes at its "AY" sample rate: 3.5469 MHz from a DDS, as in LSpectrum */
reg  [31:0] bt_dds;
reg         bt_cen;
/* 3.5469 / 94.53125 * 2^32 */
wire [32:0] bt_next = {1'b0, bt_dds} + BT_DDS_STEP;
always @(posedge clk_sd)
begin
    bt_dds <= bt_next[31:0];
/* the Bluetooth audio stream */
    bt_cen <= bt_next[32];
end

bt_i2s u_bt (
    .clk      (clk_sd),
    .rst_n    (rst_sd_n),
    .ay_cen   (bt_cen),
    .ay_sound (snd),
    .beeper   (1'b0),
    .i2s_bclk (bt_bclk),
    .i2s_lrck (bt_lrck),
    .i2s_data (bt_data)
);

/* Tape loader hardware + ESP32 link (clk_sd). The pulse player counts C64 cycles */
/* (cen_tgl toggles once per phi cycle while the cassette motor is on). */
reg        cen_tgl;
always @(posedge clk or negedge c64_rst_n)
    if (!c64_rst_n)
    begin
/* no toggle */
        cen_tgl <= 1'b0;
    end
/* (cpu_ce is off while frozen / held) */
    else if (cpu_ce && cass_motor)
    begin
        cen_tgl <= !cen_tgl;
    end

wire       l_tape_on, l_tape_lvl;
/* the OSD port */
wire       osd_we;
wire [9:0] osd_addr;
wire [7:0] osd_data;

/* core ID 4336_0003: link version 3 = C64 ROMs in the ROM area of the position L64 is installed in */
/* (found by its tag A5 5A 24 DB); an ESP32 firmware that installs them at the old fixed address */
/* 0x580000 does not recognise it */
tape_loader #(.BAUD_DIV(821), .CORE_ID(32'h4336_0003)) u_tape (
    .clk         (clk_sd),
    .rst_n       (rst_sd_n),
    .keys        (lkeys | jkeys),
    .keyraw      (kb_raw),
    .cen_tgl     (cen_tgl),
    .mic         (cass_write),
    .hold        (l_hold),
    .tape_on     (l_tape_on),
    .tape_turbo  (),
    .tape_lvl    (l_tape_lvl),
    .osd_on      (l_osd_on),
    .osd_full    (l_osd_full),
    .osd_we      (osd_we),
    .osd_addr    (osd_addr),
    .osd_data    (osd_data),
    .int_pos     (),
    .cont_on     (l_cont_on),
    .joy_mode    (joy_mode),
    .fl_en       (fl_en),
    .fl_ncs      (fl_ncs),
    .fl_dclk     (fl_dclk),
    .fl_mosi     (fl_mosi),
    .fl_miso     (f_miso),
    .reload      (l_reload),
    .mctl        (l_mctl),
    .mstat       ({3'd0, d_dirty, d_led, d_motor, d_track}),
    .mclr        (l_mclr),
    .mclr_we     (l_mclr_we),
    .snap_freeze (snap_freeze),
    .snap_req    (snap_req),
    .snap_cmd    (snap_cmd),
    .snap_addr   (snap_addr),
    .snap_wdata  (snap_wdata),
    .snap_frozen (frz_q),
    .snap_ack    (snap_ack),
    .snap_rdata  (snap_rdata),
    .bt_tx       (bt_tx),
    .bt_rx       (bt_rx),
    .esp_sck     (esp_sck),
    .esp_mosi    (esp_mosi),
    .esp_cs_n    (esp_cs_n),
    .esp_miso    (esp_miso),
    .esp_irq     (esp_irq)
);

reg [1:0] ton_s;
always @(posedge clk) ton_s <= {ton_s[0], l_tape_on};
/* the cassette's sense and read lines */
assign cass_sense = !ton_s[1];
assign cass_read  = !ton_s[1] || l_tape_lvl;

/* Snapshot command port (clk_sd; tape_loader SNAPCMD/SNAPDAT, the ESP32's MRD/MWR */
/* bursts): command codes as LSpectrum (zx_bus.v) */
/* 1 MRD  read  SDRAM byte at addr[17:0] (CPU frozen)      -> rdata[7:0] */
/* While the frame buffer hold is on (CTL[2], screenshots): the byte at addr[16:0] of */
/* the newest frame buffer instead (the C64 may run) */
/* 2 MWR  write wdata[7:0] to addr[17:0]  (CPU frozen) */
/* 3 REG  addr[2:0] = 0 -> {P, Y, X, A}, 1 -> {PC, S (16 bits, 01xx)} (T65 Regs, static while */
/* frozen), 2 / 3 -> CIA1 / CIA2 {CRB, CRA, 3'b0, IMR} */
/* 4 CTL  wdata[0] 0 -> 1: restore mode on (it ends by itself at the first opcode fetch after an */
/* RTI), wdata[1] = CPU-only reset (level), wdata[2] = frame buffer hold (screenshot); */
/* rdata[0] = restore mode */
/* others: done at once, rdata 0 */
/* Addresses 0x20000-0x2FFFF are the 1541's track buffer (MRD / MWR without a freeze). */
reg  [2:0] sreq_s;
reg  [1:0] sfz_s;
/* track buffer access: 1 = address out, 2 = data in */
reg  [1:0] tb_st;
wire       tb_sel = !fb_rd && snap_addr[17:16] == 2'b10;
assign tb_we = sreq_s[2] != snap_ack && tb_sel && snap_cmd == SNAP_MWR && tb_st == 2'd0 && !sm_pend;
/* the track buffer's address and data */
assign tb_a  = snap_addr[12:0];
assign tb_d  = snap_wdata[7:0];
always @(posedge clk_sd or negedge rst_sd_n)
/* at reset */
    if (!rst_sd_n)
    begin
        sreq_s     <= 3'b000;
        sfz_s      <= 2'b00;
/* no answer */
        snap_ack   <= 1'b0;
        snap_rdata <= 32'd0;
        sm_pend    <= 1'b0;
/* no track buffer access, no restore mode */
        tb_st      <= 2'd0;
        s_rm       <= 1'b0;
        s_rst      <= 1'b0;
/* no hold */
        fb_hold    <= 1'b0;
    end
    else
    begin
        sreq_s <= {sreq_s[1:0], snap_req};
        if (tb_st != 2'd0)
        begin
/* the track buffer access takes three clocks */
            tb_st <= tb_st + 2'd1;
        end
/* tb_q holds the byte (MRD) now */
        if (tb_st == TB_DONE)
        begin
            tb_st      <= 2'd0;
            snap_rdata <= {24'd0, tb_q};
/* acknowledged; the freeze in this domain */
            snap_ack   <= sreq_s[2];
        end
        sfz_s  <= {sfz_s[0], frz_q};
        if (sm_pend)
        begin
/* a memory access ends */
            if (a_busy && !a_bus && !a_cpu && !a_fb && ram_ack)
            begin
                sm_pend    <= 1'b0;
                snap_rdata <= {24'd0, ram_dout};
/* acknowledged */
                snap_ack   <= sreq_s[2];
            end
        end
        else if (sreq_s[2] != snap_ack && tb_st == 2'd0 && tb_sel && (snap_cmd == 4'd1 || snap_cmd == SNAP_MWR))
        begin
/* track buffer: no freeze needed */
            tb_st <= 2'd1;
        end
        else if (sreq_s[2] != snap_ack && tb_st == 2'd0 && !(a_busy && !a_bus && !a_cpu && !a_fb))
        begin
            case (snap_cmd)
/* a memory read or write needs the freeze (or a screenshot) */
                4'd1, 4'd2:
                    if (sfz_s[1] || fb_rd)
                    begin
                        sm_pend <= 1'b1;
                    end
                    else
                    begin
/* refused: 0 */
                        snap_rdata <= 32'd0;
                        snap_ack <= sreq_s[2];
                    end
                4'd3:
                begin
/* the register words */
                    case (snap_addr[2:0])
                        3'd0: snap_rdata <= cpu_regs[31:0];
                        3'd1: snap_rdata <= cpu_regs[63:32];
/* the CIAs' state */
                        3'd2: snap_rdata <= {8'd0, cia1_st};
                        default: snap_rdata <= {8'd0, cia2_st};
                    endcase
                    snap_ack <= sreq_s[2];
                end
/* the control word */
                4'd4:
                begin
                    s_rm       <= snap_wdata[0];
                    s_rst      <= snap_wdata[1];
/* the frame buffer hold; the answer */
                    fb_hold    <= snap_wdata[2];
                    snap_rdata <= {31'd0, rmode};
                    snap_ack   <= sreq_s[2];
                end
/* unknown commands answer 0 */
                default:
                begin
                    snap_rdata <= 32'd0;
                    snap_ack <= sreq_s[2];
                end
            endcase
        end
    end

/* Video */
wire [17:0] f_rgb;
wire        f_hs, f_vs, f_act;

c64_fb u_fb (
    .clk      (clk),
    .rst_n    (por_n),
    .pixel    (k_pixel),
    .rx       (k_rx),
    .rline    (k_rline),
    .hold     (fb_hold),
    .newest   (fb_newest),
    .clk_sd   (clk_sd),
    .rst_sd_n (rst_sd_n),
    .m_req    (fb_req),
    .m_we     (fb_we),
    .m_addr   (fb_addr),
    .m_wdata  (fb_wdata),
    .m_ack    (fb_ack),
    .m_rdata  (ram_dout_w),
    .pclk     (pclk),
    .prst_n   (prst_n),
    .m60      (m60),
    .rgb      (f_rgb),
    .hsync    (f_hs),
    .vsync    (f_vs),
    .active   (f_act)
);

/* the OSD and the VGA pins */
c64_video #(.FONT_HEX(FONT_HEX)) u_video (
    .clk       (pclk),
    .red       (f_rgb[17:12]),
    .green     (f_rgb[11:6]),
    .blue      (f_rgb[5:0]),
    .hsync     (f_hs),
    .vsync     (f_vs),
    .active    (f_act),
    .osd_wclk  (clk_sd),
    .osd_we    (osd_we),
    .osd_waddr (osd_addr),
    .osd_wdata (osd_data),
    .osd_on    (l_osd_on),
    .osd_full  (l_osd_full),
    .vga_r     (vga_r),
    .vga_g     (vga_g),
    .vga_b     (vga_b),
    .vga_hs    (vga_hs),
    .vga_vs    (vga_vs)
);

/* LED (active low): off; fast blink = ROM image missing in flash */
reg [22:0] blink;
always @(posedge clk)
begin
    blink <= blink + 23'd1;
/* on = the 1541's LED */
    led   <= bad_image ? blink[21] : !d_led;
end

endmodule

`default_nettype wire
