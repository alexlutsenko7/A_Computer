/* LAmiga -- an Amiga 1200 on the QMTECH Cyclone 10 LP 10CL025 core board with the */
/* Extra_PCB_CycloneIV I/O board and the pad board on header U7 (same pins as the other machines). */
/* 10CL025 only. */
/* */
/* The machine itself is Minimig-AGA in its MiST port with the TG68K CPU (../../MINIMIG, */
/* unchanged): AGA chipset, 68020, 2 MB chip RAM and fast RAM in the SDRAM, Gayle IDE. Ours are */
/* the PLL for the 50 MHz oscillator (am_pll.v), the ESP32's way into the core's SPI ports */
/* (am_spi.v), the keyboard and mouse (am_keyboard.v), the video output with the OSD (am_video.v) */
/* and this top level. */
/* */
/* Application image of the machine menu (AMenu/, docs/PLAN.md), installed from the SD card into */
/* one of the flash's machine positions. The Amiga has no ROM in the flash: on the MiST its ARM */
/* controller loads the Kickstart into the SDRAM, serves the floppies (ADF) and the hard disk */
/* images (HDF) and sets the machine up, all over SPI. Here the ESP32 does that */
/* (ESP32/v2/src/amiga.cpp) through the link's flash stream frames (am_spi.v). Until it has */
/* loaded a Kickstart the CPU is held (the core's reset value). */
/* */
/* Clocks: amiga_clk (the core's) with am_pll.v: clk_28 the chipset, clk_114 the SDRAM controller */
/* and the CPU, clk_sdram the SDRAM clock (inverted, DDIO, as the other machines); */
/* next_pll2: clk56 the tape loader with the ESP32 link, asynchronous to the rest. */
/* */
/* Controls: */
/* KEY0          reset everything (the ESP32 restarts and loads the Amiga again) */
/* Ctrl+Alt+Del  back to the machine menu, as KEY1 (when the keys are released) */
/* KEY1          back to the machine menu (reconfigures to the factory image) */
/* Ctrl + both Amiga keys (Windows keys; Menu = right Amiga): the Amiga's own reset */
/* joysticks     DB9-1 and pad 1 = the Amiga's joystick port (port 2), DB9-2 and pad 2 = its */
/*               mouse port (port 1); press fire once to switch port 2 on (the core's rule); */
/*               Insert makes port 1's joystick the mouse and back (am_keyboard.v) */
/* mouse         USB mouse through the keyboard module (port 1) */
/* keyboard      am_keyboard.v: the Amiga's keys; F12 disk menu, F11 Bluetooth menu (ESP32) */
/* LED           on 2.7 s after the start */
`default_nettype none

module LAmiga (
    input  wire        CLOCK_50,
    input  wire        RESET_N,
    input  wire        KEY1,
    output wire        LEDR,

/* SDRAM */
    output wire [12:0] DRAM_ADDR,
    output wire [1:0]  DRAM_BA,
    output wire        DRAM_CAS_N,
    output wire        DRAM_CKE,
    output wire        DRAM_CLK,
    output wire        DRAM_CS_N,
    inout  wire [15:0] DRAM_DQ,
    output wire        DRAM_LDQM,
    output wire        DRAM_RAS_N,
    output wire        DRAM_UDQM,
    output wire        DRAM_WE_N,

/* I/O board: VGA, 4 bits per colour (binary-weighted DAC, bit 3 = MSB) */
    output reg  [3:0]  VGA_R,
    output reg  [3:0]  VGA_G,
    output reg  [3:0]  VGA_B,
    output reg         VGA_HS,
    output reg         VGA_VS,

/* I/O board: keyboard module J5 (USB-HID -> UART); both lines are inputs (pulled up), RX = KB_OUT & KB_IN */
    input  wire        KB_OUT,
    input  wire        KB_IN,

/* SPI link from the ESP32 system controller; the SD card is on the ESP32 */
    input  wire        ESP_SCK,
    input  wire        ESP_MOSI,
    input  wire        ESP_CS_N,
    output wire        ESP_MISO,
    output wire        ESP_IRQ,

/* I/O board: audio jack, joysticks (DB9, active low) */
    output wire        AUDIO_AY,
    output wire        AUDIO_BEEP,
    input  wire        JOY1_UP_N,
    input  wire        JOY1_DOWN_N,
    input  wire        JOY1_LEFT_N,
    input  wire        JOY1_RIGHT_N,
    input  wire        JOY1_FIRE_N,
    input  wire        JOY2_UP_N,
    input  wire        JOY2_DOWN_N,
    input  wire        JOY2_LEFT_N,
    input  wire        JOY2_RIGHT_N,
    input  wire        JOY2_FIRE_N,

/* pad board on header U7: {C, B, Right, Left, Down, Up} per pad, active low; the select lines */
    input  wire [5:0]  PAD1_N,
    input  wire [5:0]  PAD2_N,
    output wire        PAD1_SEL,
    output wire        PAD2_SEL,

/* ESP32 Bluetooth audio: I2S bit clock and word select from the ESP32 (master), data to it */
    input  wire        BT_BCLK,
    input  wire        BT_LRCK,
    output wire        BT_DATA,
/* UART to the ESP32 (its RX2, GPIO16) and from it (its TX2, GPIO17) */
    output wire        BT_TX,
    input  wire        BT_RX
);

/* clock rates */
localparam integer CLK28_HZ = 28333333;
localparam integer CLK56_HZ = 56000000;
/* the machine word (tape loader MCTL): [1:0] the SPI chip select for the ESP32's bytes (am_spi.v) */
localparam integer C_SEL_LO = 0;
localparam integer C_SEL_HI = 1;
/* machine word [28:16]: the SPI frame's bytes for the core (am_spi.v; 0 = all) */
localparam integer C_LIM_LO = 16;
localparam integer C_LIM_HI = 28;
/* the core's ID in the RTC / ID registers is not used; Paula's AUDIO DAC data midpoint */
localparam [15:0] AUDIO_MID = 16'h8000;
/* pad buttons (md_pads.v): Start, A, B, C, X, Y, Z */
localparam integer P_RIGHT = 0;
localparam integer P_UP = 3;
localparam integer P_A = 4;
localparam integer P_B = 5;
localparam integer P_C = 6;
localparam integer P_START = 7;
localparam integer P_Z = 8;
localparam integer P_Y = 9;
localparam integer P_X = 10;
/* 2 s of ruclk (12.5 MHz): the syncs' hold-off after the start */
localparam [24:0] SP_RUN = 25'd25_000_000;

/* ---- clocks and resets ---- */
wire clk_114, clk_sdram, clk_28, locked1;
wire clk7_en, clk7n_en, c1, c3, cck;
wire [9:0] eclk;
wire clk56, locked2;

/* the core's clock module with its PLL (am_pll.v) */
amiga_clk u_clk (
    .rst       (1'b0),
    .clk_in    (CLOCK_50),
    .clk_114   (clk_114),
    .clk_sdram (clk_sdram),
    .clk_28    (clk_28),
    .clk7_en   (clk7_en),
    .clk7n_en  (clk7n_en),
    .c1        (c1),
    .c3        (c3),
    .cck       (cck),
    .eclk      (eclk),
    .locked    (locked1)
);

/* the loader's clock */
next_pll2 u_pll2 (
    .inclk0 (CLOCK_50),
    .c0     (clk56),
    .locked (locked2)
);

/* por28_n: power-up only (keyboard); rst56_n: the tape loader (+ KEY0); rst28: the machine (+ KEY0) */
wire       key_arst_n = RESET_N & locked1 & locked2;
reg  [2:0] por_sr = 3'd0;
reg  [2:0] r56_sr = 3'd0;
reg  [2:0] r28_sr = 3'd0;

always @(posedge clk_28 or negedge locked1)
    if (!locked1)
    begin
/* held */
        por_sr <= 3'b000;
    end
    else
    begin
/* released after three clocks */
        por_sr <= {por_sr[1:0], 1'b1};
    end
wire por28_n = por_sr[2];

always @(posedge clk56 or negedge key_arst_n)
    if (!key_arst_n)
    begin
/* held */
        r56_sr <= 3'b000;
    end
    else
    begin
/* released after three clocks */
        r56_sr <= {r56_sr[1:0], 1'b1};
    end
wire rst56_n = r56_sr[2];

always @(posedge clk_28 or negedge key_arst_n)
    if (!key_arst_n)
    begin
/* held */
        r28_sr <= 3'b000;
    end
    else
    begin
/* released after three clocks */
        r28_sr <= {r28_sr[1:0], 1'b1};
    end
wire rst28 = !r28_sr[2];

/* SDRAM clock = inverted clk_sdram through a DDIO output, as LSpectrum / DDR_TEST */
altddio_out #(
    .extend_oe_disable      ("OFF"),
    .intended_device_family ("Cyclone IV E"),
    .invert_output          ("OFF"),
    .lpm_hint               ("UNUSED"),
    .lpm_type               ("altddio_out"),
    .oe_reg                 ("UNREGISTERED"),
    .power_up_high          ("OFF"),
    .width                  (1)
) u_sdclk (
    .datain_h   (1'b0),
    .datain_l   (1'b1),
    .outclock   (clk_sdram),
    .dataout    (DRAM_CLK),
    .aclr       (1'b0),
    .aset       (1'b0),
    .oe         (1'b1),
    .outclocken (1'b1),
    .sclr       (1'b0),
    .sset       (1'b0),
    .oe_out     ()
);

/* ---- remote update block: KEY1 / Ctrl+Alt+Del back to the machine menu (as LNext) ---- */
reg  [1:0]  ru_div = 2'd0;
always @(posedge CLOCK_50) ru_div <= ru_div + 2'd1;
wire ruclk = ru_div[1];

/* KEY1: synchroniser, hold time counter; the request; the watchdog's reset */
reg  [2:0]  k1_s = 3'b111;
reg  [17:0] k1_cnt = 18'd0;
reg         ru_reconfig = 1'b0;
reg  [9:0]  wd_cnt = 10'd0;
always @(posedge ruclk) wd_cnt <= wd_cnt + 10'd1;
/* watchdog reset every 82 us: it never expires, whatever the menu set */
wire        wd_reset = wd_cnt[9];
/* KEY1 held >= 21 ms, Ctrl+Alt+Del: the request goes out when released */
reg         k1_held = 1'b0;
reg  [2:0]  cad_s = 3'd0;
reg         cad_held = 1'b0;
/* 2.7 s after configuration: LED on */
reg  [25:0] up_cnt = 26'd0;
wire        kbd_cad;

always @(posedge ruclk)
begin
    k1_s <= {k1_s[1:0], KEY1};
/* the hold time counts while the key is down */
    if (k1_s[2])
    begin
        k1_cnt <= 18'd0;
    end
    else if (!(&k1_cnt))
    begin
        k1_cnt <= k1_cnt + 18'd1;
    end
/* held for 21 ms */
    if (&k1_cnt)
    begin
        k1_held <= 1'b1;
    end
/* Ctrl+Alt+Del */
    cad_s <= {cad_s[1:0], kbd_cad};
    if (cad_s[2])
    begin
        cad_held <= 1'b1;
    end
/* reconfigure when the key or the keys are released */
    ru_reconfig <= ru_reconfig | (k1_held && k1_s[2]) | (cad_held && !cad_s[2]);
    if (!up_cnt[25])
    begin
        up_cnt <= up_cnt + 26'd1;
    end
end

/* the remote update block: back to the factory image (the menu) */
altremote_update #(
    .check_app_pof            ("false"),
    .config_device_addr_width (24),
    .in_data_width            (24),
    .out_data_width           (29),
    .operation_mode           ("remote")
) u_ru (
    .clock       (ruclk),
    .reset       (1'b0),
    .read_param  (1'b0),
    .write_param (1'b0),
    .param       (3'b100),
    .read_source (2'b00),
    .data_in     (24'd0),
    .reconfig    (ru_reconfig),
    .reset_timer (wd_reset),
    .ctl_nupdt   (1'b0),
    .busy        (),
    .data_out    ()
);

/* picture, sound and power LED from the chipset (below) */
wire        m_hs, m_vs;
wire [7:0]  m_red, m_green, m_blue;
wire [14:0] m_ldata, m_rdata;
wire        m_led;

/* ---- keyboard and mouse (clk_28, power-up reset only) ---- */
wire [1:0]  km_type;
wire [7:0]  km_data;
wire        km_strobe, km_level;
wire [2:0]  mouse_btn;
wire        amiga_rst;
/* keys for the loader, the raw keyboard word, the last mouse frame; the OSD state */
wire [17:0] lkeys28;
wire [31:0] kb_raw28, ms_raw28;
wire        l_osd_on, l_osd_full;
/* the joystick words in clk_28 (below); port 1's joystick is the mouse (Insert) */
reg  [10:0] joy_a_s1, joy_a28, joy_b_s1, joy_b28;
wire        pad_mouse;

am_keyboard #(.CLK_HZ(CLK28_HZ), .KEYMAP_HEX("rtl/am_keymap.hex")) u_kbd (
    .clk       (clk_28),
    .rst_n     (por28_n),
    .rx        (KB_OUT & KB_IN),
    .block     (l_osd_on & l_osd_full),
    .pad_dir   (joy_b28[3:0]),
    .pad_btn   (joy_b28[5:4]),
    .km_type   (km_type),
    .km_data   (km_data),
    .km_strobe (km_strobe),
    .km_level  (km_level),
    .mouse_btn (mouse_btn),
    .amiga_rst (amiga_rst),
    .pad_mouse (pad_mouse),
    .lkeys     (lkeys28),
    .cad       (kbd_cad),
    .seen      (),
    .raw       (kb_raw28),
    .mraw      (ms_raw28)
);

/* the keyboard's words into the loader's clock (levels, read slowly by the ESP32) */
reg  [17:0] lkeys_s1, lkeys56;
reg  [31:0] kb_raw_s1, kb_raw56, ms_raw_s1, ms_raw56;
always @(posedge clk56)
begin
    lkeys_s1  <= lkeys28;
    lkeys56   <= lkeys_s1;
/* the raw words */
    kb_raw_s1 <= kb_raw28;
    kb_raw56  <= kb_raw_s1;
    ms_raw_s1 <= ms_raw28;
    ms_raw56  <= ms_raw_s1;
end

/* ---- joysticks: DB9 and the pad board ---- */
wire [11:0] u7_btn1, u7_btn2;
wire        u7_md1, u7_md2;
wire [17:0] jkeys;

/* the pad board's pads */
md_pads #(.CLK_HZ(CLK56_HZ)) u_pads (
    .clk    (clk56),
    .rst_n  (rst56_n),
    .pad1_n (PAD1_N),
    .pad2_n (PAD2_N),
    .sel1   (PAD1_SEL),
    .sel2   (PAD2_SEL),
    .btn1   (u7_btn1),
    .btn2   (u7_btn2),
    .md1    (u7_md1),
    .md2    (u7_md2),
    .six1   (),
    .six2   ()
);

/* all four move in the ESP32's screens while the OSD is open */
osd_joy u_osdjoy (
    .clk    (clk56),
    .osd_on (l_osd_on),
    .joy1_n ({JOY1_FIRE_N, JOY1_RIGHT_N, JOY1_LEFT_N, JOY1_DOWN_N, JOY1_UP_N}),
    .joy2_n ({JOY2_FIRE_N, JOY2_RIGHT_N, JOY2_LEFT_N, JOY2_DOWN_N, JOY2_UP_N}),
    .pad1   (u7_btn1),
    .pad2   (u7_btn2),
    .md1    (u7_md1),
    .md2    (u7_md2),
    .keys   (jkeys)
);

/* the Amiga's joystick words, active high: [10] Start (CD32 play), [9:7] Z Y X (CD32 L, R, */
/* green), [6] A (yellow), [5] C (fire 2, blue), [4] B / DB9 fire (fire 1, red), [3:0] up, down, */
/* left, right; synchronised into clk_28 (the buttons are levels) */
wire [10:0] joy_a = {u7_btn1[P_START], u7_btn1[P_Z], u7_btn1[P_Y], u7_btn1[P_X], u7_btn1[P_A], u7_btn1[P_C],
                     u7_btn1[P_B] | !JOY1_FIRE_N, u7_btn1[P_UP:P_RIGHT] | ~{JOY1_UP_N, JOY1_DOWN_N, JOY1_LEFT_N, JOY1_RIGHT_N}};
wire [10:0] joy_b = {u7_btn2[P_START], u7_btn2[P_Z], u7_btn2[P_Y], u7_btn2[P_X], u7_btn2[P_A], u7_btn2[P_C],
                     u7_btn2[P_B] | !JOY2_FIRE_N, u7_btn2[P_UP:P_RIGHT] | ~{JOY2_UP_N, JOY2_DOWN_N, JOY2_LEFT_N, JOY2_RIGHT_N}};
always @(posedge clk_28)
begin
    joy_a_s1 <= joy_a;
    joy_a28  <= joy_a_s1;
/* the second one */
    joy_b_s1 <= joy_b;
    joy_b28  <= joy_b_s1;
end

/* ---- the loader with the ESP32 link (clk56): OSD, keys, Bluetooth UART, the machine word, */
/* and the flash stream frames that carry the core's SPI bytes (am_spi.v). Core ID 414D_0001 */
wire        osd_we;
wire [9:0]  osd_addr;
wire [7:0]  osd_data;
wire [31:0] l_mctl;
wire        fl_en, fl_ncs, fl_dclk, fl_mosi, fl_miso;
/* the machine's state for the ESP32's console: [31] the Amiga's power LED, [30:24] frames counted */
/* (vertical syncs), [23:0] the last mouse frame {id, data bytes, first data byte} */
reg  [6:0]  frames28 = 7'd0;
reg         vs28_d = 1'b1;
always @(posedge clk_28)
begin
    vs28_d <= m_vs;
/* a frame starts */
    if (vs28_d && !m_vs)
    begin
        frames28 <= frames28 + 7'd1;
    end
end
reg  [7:0]  st_s1, st56;
always @(posedge clk56)
begin
    st_s1 <= {m_led, frames28};
    st56  <= st_s1;
end
wire [31:0] l_mstat;


tape_loader #(
    .CORE_ID (32'h414D_0001),
    .FL_HALF (2),
    .FLS     (1)
) u_tape (
    .clk         (clk56),
    .rst_n       (rst56_n),
    .keys        (lkeys56 | jkeys),
    .keyraw      (kb_raw56),
    .cen_tgl     (1'b0),
    .mic         (1'b0),
    .hold        (),
    .tape_on     (),
    .tape_turbo  (),
    .tape_lvl    (),
    .osd_on      (l_osd_on),
    .osd_full    (l_osd_full),
    .osd_we      (osd_we),
    .osd_addr    (osd_addr),
    .osd_data    (osd_data),
    .bt_tx       (BT_TX),
    .bt_rx       (BT_RX),
    .esp_sck     (ESP_SCK),
    .esp_mosi    (ESP_MOSI),
    .esp_cs_n    (ESP_CS_N),
    .esp_miso    (ESP_MISO),
    .esp_irq     (ESP_IRQ),
    .int_pos     (),
    .cont_on     (),
    .joy_mode    (),
    .fl_en       (fl_en),
    .fl_ncs      (fl_ncs),
    .fl_dclk     (fl_dclk),
    .fl_mosi     (fl_mosi),
    .fl_miso     (fl_miso),
    .reload      (),
    .mctl        (l_mctl),
    .mstat       (l_mstat),
    .mclr        (),
    .mclr_we     (),
    .snap_freeze (),
    .snap_req    (),
    .snap_cmd    (),
    .snap_addr   (),
    .snap_wdata  (),
    .snap_frozen (1'b0),
    .snap_ack    (1'b0),
    .snap_rdata  (32'd0)
);

/* the flash stream port -> the core's SPI bus */
wire [2:0] m_scs;
wire       m_sck, m_sdi, m_sdo;

am_spi u_spi (
    .clk     (clk56),
    .fl_en   (fl_en),
    .fl_ncs  (fl_ncs),
    .fl_dclk (fl_dclk),
    .fl_mosi (fl_mosi),
    .fl_miso (fl_miso),
    .sel     (l_mctl[C_SEL_HI:C_SEL_LO]),
    .limit   (l_mctl[C_LIM_HI:C_LIM_LO]),
    .m_scs   (m_scs),
    .m_sck   (m_sck),
    .m_sdi   (m_sdi),
    .m_sdo   (m_sdo)
);

/* ---- the CPU, the SDRAM controller and the chipset (wiring as the MiST top level) ---- */
wire        tg68_rst;
wire [15:0] tg68_dat_in, tg68_dat_out;
wire [31:0] tg68_adr;
wire [2:0]  tg68_IPL;
wire        tg68_dtack, tg68_as, tg68_uds, tg68_lds, tg68_rw;
wire        tg68_ena7RD, tg68_ena7WR, tg68_ena28;
wire [15:0] tg68_cout;
wire        tg68_cpuena;
wire [3:0]  cpu_config;
wire [5:0]  memcfg;
wire        turbochipram, turbokick, cache_inhibit;
wire [31:0] tg68_cad;
wire [1:0]  tg68_cpustate;
wire        tg68_ramcs, tg68_nrst_out, tg68_clds, tg68_cuds;
wire [3:0]  tg68_CACR_out;
wire [31:0] tg68_VBR_out;
wire        tg68_ovr;
/* chip RAM bus between the chipset and the SDRAM controller */
wire [15:0] ram_data, ramdata_in;
wire [47:0] chip48;
wire [22:1] ram_address;
wire        _ram_bhe, _ram_ble, _ram_we, _ram_oe;
/* SDRAM controller outputs */
wire        reset_out;
wire [3:0]  sdram_cs;
wire [1:0]  sdram_dqm;
/* picture and sound from the chipset */

/* the CPU (68000 / 68010 / 68020 by the configuration) */
TG68K u_cpu (
    .clk           (clk_114),
    .reset         (tg68_rst),
    .clkena_in     (tg68_ena28),
    .IPL           (tg68_IPL),
    .dtack         (tg68_dtack),
    .vpa           (1'b1),
    .ein           (1'b1),
    .addr          (tg68_adr),
    .data_read     (tg68_dat_in),
    .data_write    (tg68_dat_out),
    .as            (tg68_as),
    .uds           (tg68_uds),
    .lds           (tg68_lds),
    .rw            (tg68_rw),
    .vma           (),
    .wrd           (),
    .ena7RDreg     (tg68_ena7RD),
    .ena7WRreg     (tg68_ena7WR),
    .fromram       (tg68_cout),
    .ramready      (tg68_cpuena),
    .cpu           (cpu_config[1:0]),
    .turbochipram  (turbochipram),
    .turbokick     (turbokick),
    .cache_inhibit (cache_inhibit),
    .fastramcfg    ({&memcfg[5:4], memcfg[5:4]}),
    .eth_en        (1'b1),
    .sel_eth       (),
    .frometh       (16'd0),
    .ethready      (1'b0),
    .ramaddr       (tg68_cad),
    .cpustate      (tg68_cpustate),
    .ramcs         (tg68_ramcs),
    .nResetOut     (tg68_nrst_out),
    .skipFetch     (),
    .ramlds        (tg68_clds),
    .ramuds        (tg68_cuds),
    .CACR_out      (tg68_CACR_out),
    .VBR_out       (tg68_VBR_out)
);

/* the SDRAM: chip RAM, Kickstart, fast RAM (the host port is not used) */
sdram_ctrl u_sdram (
    .cache_rst      (tg68_rst),
    .cache_inhibit  (cache_inhibit),
    .cpu_cache_ctrl (tg68_CACR_out),
    .sdata          (DRAM_DQ),
    .sdaddr         (DRAM_ADDR),
    .dqm            (sdram_dqm),
    .sd_cs          (sdram_cs),
    .ba             (DRAM_BA),
    .sd_we          (DRAM_WE_N),
    .sd_ras         (DRAM_RAS_N),
    .sd_cas         (DRAM_CAS_N),
    .sysclk         (clk_114),
    .reset_in       (locked1),
    .hostWR         (16'h0),
    .hostAddr       (24'h0),
    .hostState      ({1'b0, 2'b01}),
    .hostL          (1'b1),
    .hostU          (1'b1),
    .cpuWR          (tg68_dat_out),
    .cpuAddr        (tg68_cad[24:1]),
    .cpuU           (tg68_cuds),
    .cpuL           (tg68_clds),
    .cpustate       (tg68_cpustate),
    .cpuRAMcs       (tg68_ramcs),
    .chipWR         (ram_data),
    .chipAddr       ({1'b0, ram_address[22:1]}),
    .chipU          (_ram_bhe),
    .chipL          (_ram_ble),
    .chipRW         (_ram_we),
    .chip_dma       (_ram_oe),
    .clk7_en        (clk7_en),
    .hostRD         (),
    .hostena        (),
    .cpuRD          (tg68_cout),
    .cpuena         (tg68_cpuena),
    .chipRD         (ramdata_in),
    .chip48         (chip48),
    .reset_out      (reset_out),
    .enaRDreg       (),
    .enaWRreg       (tg68_ena28),
    .ena7RDreg      (tg68_ena7RD),
    .ena7WRreg      (tg68_ena7WR)
);

/* the SDRAM's other pins */
assign DRAM_CS_N = sdram_cs[0];
assign DRAM_LDQM = sdram_dqm[0];
assign DRAM_UDQM = sdram_dqm[1];
assign DRAM_CKE  = 1'b1;

/* the chipset: Agnus, Denise / Lisa, Paula, CIAs, Gary, Gayle, the line doubler (amber) */
minimig u_minimig (
    .cpu_address      (tg68_adr[23:1]),
    .cpu_data         (tg68_dat_in),
    .cpudata_in       (tg68_dat_out),
    ._cpu_ipl         (tg68_IPL),
    ._cpu_as          (tg68_as),
    ._cpu_uds         (tg68_uds),
    ._cpu_lds         (tg68_lds),
    .cpu_r_w          (tg68_rw),
    ._cpu_dtack       (tg68_dtack),
    ._cpu_reset       (tg68_rst),
    ._cpu_reset_in    (tg68_nrst_out),
    .cpu_vbr          (tg68_VBR_out),
    .ovr              (tg68_ovr),
    .ram_data         (ram_data),
    .ramdata_in       (ramdata_in),
    .ram_address      (ram_address[22:1]),
    ._ram_bhe         (_ram_bhe),
    ._ram_ble         (_ram_ble),
    ._ram_we          (_ram_we),
    ._ram_oe          (_ram_oe),
    .chip48           (chip48),
    .rst_ext          (rst28 | amiga_rst),
    .rst_out          (),
    .clk              (clk_28),
    .clk7_en          (clk7_en),
    .clk7n_en         (clk7n_en),
    .c1               (c1),
    .c3               (c3),
    .cck              (cck),
    .eclk             (eclk),
    .rxd              (1'b1),
    .txd              (),
    .cts              (1'b0),
    .rts              (),
    ._joy1            (~{5'd0, pad_mouse ? 11'd0 : joy_b28}),
    ._joy2            (~{5'd0, joy_a28}),
    ._joy3            (16'hFFFF),
    ._joy4            (16'hFFFF),
    .mouse_btn1       (1'b1),
    .mouse_btn2       (1'b1),
    .mouse0_btn       (mouse_btn),
    .mouse1_btn       (3'd0),
    .mouse_idx        (1'b0),
    .kbd_mouse_data   (km_data),
    .kbd_mouse_type   (km_type),
    .kbd_mouse_strobe (km_strobe),
    .kms_level        (km_level),
    ._15khz           (1'b1),
    .no_csync         (1'b1),
    .rtc              (64'd0),
    .pwrled           (m_led),
    .msdat            (),
    .msclk            (),
    .kbddat           (),
    .kbdclk           (),
    ._scs             (m_scs),
    .direct_sdi       (1'b0),
    .sdi              (m_sdi),
    .sdo              (m_sdo),
    .sck              (m_sck),
    ._hsync           (m_hs),
    ._vsync           (m_vs),
    .red              (m_red),
    .green            (m_green),
    .blue             (m_blue),
    .left             (),
    .right            (),
    .ldata            (m_ldata),
    .rdata            (m_rdata),
    .cpu_config       (cpu_config),
    .memcfg           (memcfg),
    .turbochipram     (turbochipram),
    .turbokick        (turbokick),
    .init_b           (),
    .fifo_full        (),
    .trackdisp        (),
    .secdisp          (),
    .floppy_fwr       (),
    .floppy_frd       (),
    .hd_fwr           (),
    .hd_frd           ()
);

/* ---- sound: both channels mixed -> sigma-delta pin and Bluetooth I2S ---- */
reg  [15:0] snd = 16'h8000;
wire [15:0] snd_sum = {m_ldata[14], m_ldata} + {m_rdata[14], m_rdata};
always @(posedge clk_28) snd <= snd_sum + AUDIO_MID;

/* the sigma-delta DAC of the audio pin (clk_114) */
wire audio;
sd_dac #(.W(12)) u_dac (
    .clk   (clk_114),
    .rst_n (locked1),
    .din   (snd[15:4]),
    .dout  (audio)
);

/* Bluetooth: bt_i2s low-passes at its "AY" rate, a clock enable of 3.54 MHz (clk_28 / 8) */
reg  [2:0] bt_cnt = 3'd0;
reg        bt_cen = 1'b0;
always @(posedge clk_28)
begin
    bt_cnt <= bt_cnt + 3'd1;
    bt_cen <= bt_cnt == 3'd0;
end

/* the Bluetooth audio stream */
bt_i2s u_bt (
    .clk      (clk_28),
    .rst_n    (!rst28),
    .ay_cen   (bt_cen),
    .ay_sound (snd[15:6]),
    .beeper   (1'b0),
    .i2s_bclk (BT_BCLK),
    .i2s_lrck (BT_LRCK),
    .i2s_data (BT_DATA)
);

assign AUDIO_AY   = audio;
/* no beeper pin */
assign AUDIO_BEEP = 1'b0;

/* ---- video: the core's line-doubled picture with the OSD ---- */
wire [3:0] vr, vg, vb;
wire       vhs, vvs;

am_video #(.FONT_HEX("../../AMenu/ep4_ce15/rtl/menu_font.hex")) u_video (
    .clk28     (clk_28),
    .red       (m_red),
    .green     (m_green),
    .blue      (m_blue),
    .hs_n      (m_hs),
    .vs_n      (m_vs),
    .osd_wclk  (clk56),
    .osd_we    (osd_we),
    .osd_waddr (osd_addr),
    .osd_wdata (osd_data),
    .osd_on    (l_osd_on),
    .osd_full  (l_osd_full),
    .vga_r     (vr),
    .vga_g     (vg),
    .vga_b     (vb),
    .vga_hs    (vhs),
    .vga_vs    (vvs)
);

/* Syncs off for 2 s after the start (as the other machines): the monitor first sees the mode */
/* with a picture, so its auto-adjust finds the picture's edges */
reg  [2:0]  sp_run = 3'd0;
reg  [24:0] sp_cnt = 25'd0;
reg         sp_off = 1'b1;
always @(posedge ruclk)
begin
    sp_run <= {sp_run[1:0], !rst28};
/* the video does not run yet: syncs off */
    if (!sp_run[2])
    begin
        sp_cnt <= 25'd0;
        sp_off <= 1'b1;
    end
/* the delay counts */
    else if (sp_cnt != SP_RUN)
    begin
        sp_cnt <= sp_cnt + 25'd1;
    end
    else
    begin
        sp_off <= 1'b0;
    end
end

/* the sync-off flag in the pixel domain; the I/O registers of the VGA pins */
reg [1:0] sp_s = 2'b11;
always @(posedge clk_28)
begin
    sp_s   <= {sp_s[0], sp_off};
    VGA_R  <= sp_s[1] ? 4'd0 : vr;
/* green and blue */
    VGA_G  <= sp_s[1] ? 4'd0 : vg;
    VGA_B  <= sp_s[1] ? 4'd0 : vb;
/* off: the syncs keep their level (no edges) */
    if (!sp_s[1])
    begin
        VGA_HS <= vhs;
        VGA_VS <= vvs;
    end
end

/* debug words for the ESP32's console ("amiga dbg"), chosen by the machine word's bits [7:4]: */
/* 1 the CPU's last chip-bus address (32 bits, at the address strobe), 2 bus cycles counted, 3 CPU clock */
/* enables counted, 4 lines counted, 5 {IPL, cpustate, ramcs, cpuena, dtack, as, rw, reset out, _cpu_reset, */
/* memcfg, cpu_config}, 6 the last chip-bus instruction fetch's address (cpustate 0), 7 the alert code the */
/* CPU wrote to chip RAM 0x100 (exec's crash code), 8 the fetch before the privilege violation handler */
/* (0xF80C80, Kickstart 3.1.4) was entered for the last time it took its crash branch (0xF80C96), 9..16 the CPU's */
/* last eight chip-bus writes before that crash branch {address[15:0], data} (9 = oldest); read through two */
/* flip-flops (a counter may read torn now and then) */
reg  [31:0] dbg_adr = 32'd0;
reg  [31:0] dbg_fetch = 32'd0;
reg  [31:0] dbg_alert = 32'd0;
reg  [31:0] dbg_precrash = 32'd0;
/* the crash handler's address range (Kickstart 3.1.4) */
localparam [31:0] PRIV_ENTRY = 32'h00F8_0C80;
/* the Kickstart's crash handler (3.1.4): the first fetch there freezes the debug build's exception record */
localparam [31:0] CRASH_ENTRY = 32'h00F8_3F38;
reg         crash_seen = 1'b0;
localparam [31:0] PRIV_CRASH = 32'h00F8_0C96;
reg  [31:0] dbg_pre_priv = 32'd0;
/* the write log: eight entries, frozen at the crash branch */
reg  [31:0] wlog [0:7];
reg  [2:0]  wlog_i = 3'd0;
reg         wlog_frozen = 1'b0;
integer     wl;
initial
begin
    for (wl = 0; wl < 8; wl = wl + 1)
    begin
        wlog[wl] = 32'd0;
    end
end
localparam [31:0] ALERT_HI_ADR = 32'h0000_0100;
localparam [31:0] ALERT_LO_ADR = 32'h0000_0102;
reg  [31:0] dbg_bus = 32'd0;
reg  [31:0] dbg_ena = 32'd0;
reg  [31:0] dbg_lines = 32'd0;
reg         as_d = 1'b1;
reg         hs28_d = 1'b1;
always @(posedge clk_114)
begin
    as_d <= tg68_as;
/* a CPU reset arms the crash record again */
    if (!tg68_rst)
    begin
        crash_seen <= 1'b0;
    end
/* a bus cycle starts */
    if (as_d && !tg68_as)
    begin
        dbg_adr <= tg68_adr;
        dbg_bus <= dbg_bus + 32'd1;
/* an instruction fetch: where the program is */
        if (tg68_cpustate == 2'd0)
        begin
            dbg_fetch <= tg68_adr;
/* the privilege violation handler is entered: where from; it takes its crash branch: keep that */
            if ((tg68_adr == PRIV_ENTRY) && (dbg_fetch != PRIV_ENTRY))
            begin
                dbg_pre_priv <= dbg_fetch;
            end
            if (tg68_adr == PRIV_CRASH)
            begin
                dbg_precrash <= dbg_pre_priv;
                wlog_frozen  <= 1'b1;
            end
/* the first time in the crash handler: the exceptions before it are kept */
            if ((tg68_adr == CRASH_ENTRY) && !crash_seen)
            begin
                crash_seen <= 1'b1;
            end
        end
/* every write into the log until it is frozen */
        if (!tg68_rw && !wlog_frozen)
        begin
            wlog[wlog_i] <= {tg68_adr[15:0], tg68_dat_out};
            wlog_i       <= wlog_i + 3'd1;
        end
/* writes of the alert code */
        if (!tg68_rw && (tg68_adr == ALERT_HI_ADR))
        begin
            dbg_alert[31:16] <= tg68_dat_out;
        end
        if (!tg68_rw && (tg68_adr == ALERT_LO_ADR))
        begin
            dbg_alert[15:0] <= tg68_dat_out;
        end
    end
/* the CPU's clock enables */
    if (tg68_ena28)
    begin
        dbg_ena <= dbg_ena + 32'd1;
    end
end
always @(posedge clk_28)
begin
    hs28_d <= m_hs;
/* a line */
    if (hs28_d && !m_hs)
    begin
        dbg_lines <= dbg_lines + 32'd1;
    end
end
wire [31:0] dbg_misc = {tg68_IPL, tg68_cpustate, tg68_ramcs, tg68_cpuena, tg68_dtack, tg68_as, tg68_rw, tg68_nrst_out,
                        tg68_rst, 9'd0, memcfg, cpu_config};
reg  [31:0] dbg_mux;
always @(*)
begin
    case (l_mctl[7:4])
        4'd1: dbg_mux = dbg_adr;
        4'd2: dbg_mux = dbg_bus;
        4'd3: dbg_mux = dbg_ena;
        4'd4: dbg_mux = dbg_lines;
        4'd5: dbg_mux = dbg_misc;
        4'd6: dbg_mux = dbg_fetch;
        4'd7: dbg_mux = dbg_alert;
        4'd8: dbg_mux = dbg_precrash;
        4'd9: dbg_mux = wlog[wlog_i];
        4'd10: dbg_mux = wlog[wlog_i + 3'd1];
        4'd11: dbg_mux = wlog[wlog_i + 3'd2];
        4'd12: dbg_mux = wlog[wlog_i + 3'd3];
        4'd13: dbg_mux = wlog[wlog_i + 3'd4];
        4'd14: dbg_mux = wlog[wlog_i + 3'd5];
        4'd15: dbg_mux = wlog[wlog_i + 3'd6];
        default: dbg_mux = 32'd0;
    endcase
end
reg  [31:0] dbg_s1, dbg56;
always @(posedge clk56)
begin
    dbg_s1 <= dbg_mux;
    dbg56  <= dbg_s1;
end
assign l_mstat = (l_mctl[7:4] == 4'd0) ? {st56, ms_raw56[31:8]} : dbg56;

/* LED (active low): on from 2.7 s after the start */
assign LEDR = up_cnt[25];

endmodule

/* other files keep the default net type */
`default_nettype wire
