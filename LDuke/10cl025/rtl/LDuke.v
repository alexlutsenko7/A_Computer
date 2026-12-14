/* LDuke -- Duke Nukem 3D on the QMTECH Cyclone 10 LP 10CL025 core board with the I/O board */
/* (revision 2) on header U8 and the pad board on U7. 10CL025 only. LQuake's machine (RV32IMF CPU at 66 MHz, */
/* SDRAM at 132 MHz) with LDoom's OPL2 and the Build engine's drawing unit (rtl/dk_accel.v). */
/* */
/* Application image of the machine menu (AMenu/), installed from the SD card into one of the */
/* flash's three machine positions (machine file LDuke_10cl025.LMC); its ROM area holds the game's */
/* program (sw/, image ../lduke_rom.hex), which the boot ROM copies into the SDRAM. The game's */
/* data (DUKE3D.GRP) stays on the SD card: the ESP32 hands the game its pieces through the mailbox */
/* (ESP32/v2/src/duke.cpp); the CPU runs as soon as the ESP32 lets it go (MCTL). */
/* */
/* Clocks: */
/* lq_pll     clk_sd  132 MHz  SDRAM controller (CAS latency 3), the CPU's bus bridge, the frame fetch */
/* clk_sdo 132 MHz  delayed: SDRAM clock (inverted, DDIO), as the other machines */
/* clk      66 MHz  CPU (VexRiscv), the drawing units, registers, sound, keyboard, pads, loader + */
/* ESP32 link; rising edges aligned with clk_sd */
/* atari_vpll pclk    25.208 MHz VGA pixel clock: 640 x 480 @ 60 Hz */
/* */
/* Controls (the game's: sw/port/dk_input.c): */
/* KEY0 (F3)     reset everything (the ESP32 restarts) */
/* Ctrl+Alt+Del  back to the machine menu, as KEY1 (when the keys are released) */
/* Mode 2 s      a pad board pad's Mode held for 2 s: back to the machine menu (a short press is */
/* the game's: the LDuke menu) */
/* KEY1 (G1)     back to the machine menu (reconfigures to the factory image) */
/* LED           on 2.7 s after the start */
`default_nettype none

module LDuke #(
    parameter         SD_PHASE_PS = "1250"
)(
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

/* I/O board: VGA, 4 bits per colour */
    output reg  [3:0]  VGA_R,
    output reg  [3:0]  VGA_G,
    output reg  [3:0]  VGA_B,
    output reg         VGA_HS,
    output reg         VGA_VS,

/* I/O board: keyboard (USB-HID -> UART); RX = KB_OUT & KB_IN */
    input  wire        KB_OUT,
    input  wire        KB_IN,

/* SPI link from the ESP32 system controller; the SD card is on the ESP32 */
    input  wire        ESP_SCK,
    input  wire        ESP_MOSI,
    input  wire        ESP_CS_N,
    output wire        ESP_MISO,
    output wire        ESP_IRQ,

/* I/O board: audio, joysticks (DB9, active low) */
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

/* ESP32: I2S (Bluetooth audio), UART (Bluetooth menu) */
    input  wire        BT_BCLK,
    input  wire        BT_LRCK,
    output wire        BT_DATA,
    output wire        BT_TX,
    input  wire        BT_RX
);

/* clk's frequency */
localparam integer CLK_HZ = 66000000;
/* the loader's UART: 115200 baud at CLK_HZ */
localparam integer BAUD_DIV = 573;
/* the Mode button in md_pads' button word; Mode held this long (2 s) = back to the machine menu */
localparam integer P_MODE         = 11;
localparam [31:0]  MODE_HOLD_CLKS = 2 * CLK_HZ;
/* snapshot port commands: memory read, memory write */
localparam [3:0] SNAP_MRD = 4'd1;
localparam [3:0] SNAP_MWR = 4'd2;
/* MCTL bits 6:0: the 256 KB page of the ESP32's memory commands */
localparam integer PAGE_BITS = 7;
/* MCLR bit 0: the mailbox request is done */
localparam integer ST_MBOX = 0;

/* ---- clocks and resets ---- */
wire clk, clk_sd, clk_sdo, locked, pclk, vlocked;

lq_pll #(.SD_PHASE_PS(SD_PHASE_PS)) u_pll (
    .inclk0 (CLOCK_50),
    .c0     (clk_sd),
    .c1     (clk_sdo),
    .c2     (clk),
    .locked (locked)
);

/* the VGA pixel clock: only the 60 Hz output of the PLL is used */
atari_vpll u_vpll (
    .inclk0 (CLOCK_50),
    .c0     (),
    .c1     (pclk),
    .locked (vlocked)
);

/* por_n: power-up only (keyboard, pads); rst_n: the machine (+ KEY0); rst_sd_n: clk_sd (+ KEY0) */
wire       kbd_cad;
reg  [2:0] por_sr, rst_sr, rsd_sr;
reg        cad_q;
/* KEY0 and the PLL */
wire       key_arst_n = RESET_N & locked;
always @(posedge clk or negedge locked)
    if (!locked)
    begin
/* held */
        por_sr <= 3'b000;
    end
    else
    begin
        por_sr <= {por_sr[1:0], 1'b1};
    end
wire por_n = por_sr[2];
/* Ctrl+Alt+Del, registered */
always @(posedge clk or negedge por_n)
    if (!por_n)
    begin
        cad_q <= 1'b0;
    end
    else
    begin
/* as the keyboard reports it */
        cad_q <= kbd_cad;
    end
always @(posedge clk or negedge key_arst_n)
    if (!key_arst_n)
    begin
/* held */
        rst_sr <= 3'b000;
    end
    else
    begin
        rst_sr <= {rst_sr[1:0], 1'b1};
    end
wire rst_n = rst_sr[2];
/* the SDRAM domain's reset */
always @(posedge clk_sd or negedge key_arst_n)
    if (!key_arst_n)
    begin
/* the SDRAM domain's reset */
        rsd_sr <= 3'b000;
    end
    else
    begin
        rsd_sr <= {rsd_sr[1:0], 1'b1};
    end
wire rst_sd_n = rsd_sr[2];

/* SDRAM clock = inverted clk_sdo through a DDIO output, as the other machines */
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
    .outclock   (clk_sdo),
    .dataout    (DRAM_CLK),
    .aclr       (1'b0),
    .aset       (1'b0),
    .oe         (1'b1),
    .outclocken (1'b1),
    .sclr       (1'b0),
    .sset       (1'b0),
    .oe_out     ()
);
wire [15:0] dq_o;
wire        dq_oe;
/* tri-state data pins */
assign DRAM_DQ = dq_oe ? dq_o : 16'hzzzz;

/* the pixel domain's reset */
reg [2:0] prst_sr;
always @(posedge pclk or negedge vlocked)
    if (!vlocked)
    begin
/* asserted; released after three pixel clocks */
        prst_sr <= 3'b000;
    end
    else
    begin
        prst_sr <= {prst_sr[1:0], 1'b1};
    end
wire prst_n = prst_sr[2];

/* ---- remote update: KEY1 / Ctrl+Alt+Del / Mode 2 s back to the machine menu (as LNES) ---- */
reg  [1:0]  ru_div = 2'd0;
always @(posedge CLOCK_50) ru_div <= ru_div + 2'd1;
wire ruclk = ru_div[1];
/* KEY1's synchroniser and hold counter */
reg  [2:0]  k1_s;
reg  [17:0] k1_cnt;
/* the reconfiguration request; the watchdog's reset */
reg         ru_reconfig = 1'b0;
reg  [9:0]  wd_cnt = 10'd0;
always @(posedge ruclk) wd_cnt <= wd_cnt + 10'd1;
/* the watchdog's reset every 82 us */
wire        wd_reset = wd_cnt[9];
/* KEY1 held >= 21 ms, Ctrl+Alt+Del: the request when released; Mode 2 s: at once */
reg         k1_held = 1'b0;
reg  [2:0]  cad_s = 3'd0;
reg         cad_held = 1'b0;
/* Mode held for 2 s */
reg         r_mode_menu = 1'b0;
reg  [2:0]  mode_s = 3'd0;
/* 2.7 s after configuration: LED on */
reg  [25:0] up_cnt = 26'd0;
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
/* counting */
        k1_cnt <= k1_cnt + 18'd1;
    end
    if (&k1_cnt)
    begin
        k1_held <= 1'b1;
    end
/* Ctrl+Alt+Del */
    cad_s <= {cad_s[1:0], cad_q};
    if (cad_s[2])
    begin
        cad_held <= 1'b1;
    end
/* Mode's request */
    mode_s <= {mode_s[1:0], r_mode_menu};
/* reconfigure */
    ru_reconfig <= ru_reconfig | (k1_held && k1_s[2]) | (cad_held && !cad_s[2]) | mode_s[2];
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

/* ---- keyboard: the raw report for the CPU, the loader keys, Ctrl+Alt+Del ---- */
wire [17:0] lkeys;
wire [31:0] kb_raw;
wire        l_osd_on, l_osd_full;
/* the keyboard */
nes_keyboard #(.CLK_HZ(CLK_HZ)) u_kbd (
    .clk       (clk),
    .rst_n     (por_n),
    .rx        (KB_OUT & KB_IN),
    .block     (l_osd_on & l_osd_full),
    .btn1      (),
    .btn2      (),
    .reset_key (),
    .lkeys     (lkeys),
    .f8_tgl    (),
    .cad       (kbd_cad),
    .seen      (),
    .raw       (kb_raw)
);

/* ---- joysticks (synchronised, 1 = pressed) and the pad board ---- */
reg  [4:0] j1_s1, j1, j2_s1, j2;
always @(posedge clk)
begin
    j1_s1 <= ~{JOY1_FIRE_N, JOY1_RIGHT_N, JOY1_LEFT_N, JOY1_DOWN_N, JOY1_UP_N};
/* the first joystick */
    j1    <= j1_s1;
    j2_s1 <= ~{JOY2_FIRE_N, JOY2_RIGHT_N, JOY2_LEFT_N, JOY2_DOWN_N, JOY2_UP_N};
/* the second joystick */
    j2    <= j2_s1;
end
/* the pads: {Mode, X, Y, Z, Start, C, B, A, Up, Down, Left, Right}, 1 = pressed */
wire [11:0] u7_btn1, u7_btn2;
wire        u7_md1, u7_md2, u7_six1, u7_six2;
md_pads #(.CLK_HZ(CLK_HZ)) u_pads (
    .clk    (clk),
    .rst_n  (por_n),
    .pad1_n (PAD1_N),
    .pad2_n (PAD2_N),
    .sel1   (PAD1_SEL),
    .sel2   (PAD2_SEL),
    .btn1   (u7_btn1),
    .btn2   (u7_btn2),
    .md1    (u7_md1),
    .md2    (u7_md2),
    .six1   (u7_six1),
    .six2   (u7_six2)
);
/* Mode held for 2 s on either pad: back to the machine menu */
reg  [31:0] r_mode_cnt = 32'd0;
always @(posedge clk)
begin
/* the hold time counts while Mode is down */
    if (!(u7_btn1[P_MODE] | u7_btn2[P_MODE]))
    begin
        r_mode_cnt <= 32'd0;
    end
    else if (r_mode_cnt != MODE_HOLD_CLKS)
    begin
/* counting */
        r_mode_cnt <= r_mode_cnt + 32'd1;
    end
/* held for 2 s: set until the FPGA reconfigures */
    if (r_mode_cnt == MODE_HOLD_CLKS)
    begin
        r_mode_menu <= 1'b1;
    end
end
/* all four joysticks as loader keys while the ESP32's screen is open */
wire [17:0] jkeys;
osd_joy u_osdjoy (
    .clk    (clk),
    .osd_on (l_osd_on),
    .joy1_n ({JOY1_FIRE_N, JOY1_RIGHT_N, JOY1_LEFT_N, JOY1_DOWN_N, JOY1_UP_N}),
    .joy2_n ({JOY2_FIRE_N, JOY2_RIGHT_N, JOY2_LEFT_N, JOY2_DOWN_N, JOY2_UP_N}),
    .pad1   (u7_btn1),
    .pad2   (u7_btn2),
    .md1    (u7_md1),
    .md2    (u7_md2),
    .keys   (jkeys)
);

/* ---- the configuration flash ---- */
wire f_dclk, f_ncs, f_mosi, f_miso;
flash_if u_flash (
    .dclk (f_dclk),
    .ncs  (f_ncs),
    .mosi (f_mosi),
    .miso (f_miso)
);

/* ---- tape loader hardware = the ESP32 link: OSD, keys, Bluetooth UART, memory commands, MCTL. */
/* Core ID 444B_0001 ("DK"). */
wire        osd_we;
wire [9:0]  osd_addr;
wire [7:0]  osd_data;
/* the snapshot port: here only the memory commands */
wire        snap_req;
wire [3:0]  snap_cmd;
wire [17:0] snap_addr;
/* its data */
wire [31:0] snap_wdata;
reg         snap_ack;
reg  [31:0] snap_rdata;
/* the machine registers */
wire [31:0] l_mctl, l_mclr;
wire        l_mclr_we;
wire        mbox;
/* the loader's hardware (core ID "DK") */
next_loader #(.CORE_ID(32'h444B_0001), .BAUD_DIV(BAUD_DIV)) u_tape (
    .clk         (clk),
    .rst_n       (rst_n),
    .keys        (lkeys | jkeys),
    .keyraw      (kb_raw),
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
    .int_pos     (),
    .cont_on     (),
    .joy_mode    (),
    .fl_en       (),
    .fl_ncs      (),
    .fl_dclk     (),
    .fl_mosi     (),
    .fl_miso     (1'b1),
    .reload      (),
    .mctl        (l_mctl),
    .mstat       ({31'd0, mbox}),
    .mclr        (l_mclr),
    .mclr_we     (l_mclr_we),
    .snap_freeze (),
    .snap_req    (snap_req),
    .snap_cmd    (snap_cmd),
    .snap_addr   (snap_addr),
    .snap_wdata  (snap_wdata),
    .snap_frozen (1'b0),
    .snap_ack    (snap_ack),
    .snap_rdata  (snap_rdata),
    .bt_tx       (BT_TX),
    .bt_rx       (BT_RX),
    .esp_sck     (ESP_SCK),
    .esp_mosi    (ESP_MOSI),
    .esp_cs_n    (ESP_CS_N),
    .esp_miso    (ESP_MISO),
    .esp_irq     (ESP_IRQ)
);

/* Memory commands (codes as the other machines): 1 MRD the SDRAM byte at MCTL[6:0] * 256 KB + */
/* addr[17:0]; 2 MWR write it; others: done at once, 0. The byte port is a toggle handshake */
/* with the SDRAM side (lq_bus). */
reg  [1:0]  sreq_s;
reg         x_tgl, x_we, x_busy;
/* the access in flight is a write already answered (posted) */
reg         x_post;
reg  [24:0] x_addr;
/* the byte to write */
reg  [7:0]  x_din;
wire        x_done;
wire [7:0]  x_dout;
/* the answer's toggle, synchronised */
reg  [2:0]  xd_s;
always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
/* no request */
        sreq_s     <= 2'b00;
        snap_ack   <= 1'b0;
        snap_rdata <= 32'd0;
/* no access */
        x_tgl      <= 1'b0;
        x_we       <= 1'b0;
        x_busy     <= 1'b0;
        x_post     <= 1'b0;
/* no address */
        x_addr     <= 25'd0;
        x_din      <= 8'd0;
        xd_s       <= 3'd0;
    end
    else
    begin
/* the request, synchronised */
        sreq_s <= {sreq_s[0], snap_req};
        xd_s   <= {xd_s[1:0], x_done};
/* the byte access is done: its byte is the answer */
        if (x_busy)
        begin
            if (xd_s[2] == x_tgl)
            begin
                x_busy     <= 1'b0;
                x_post     <= 1'b0;
/* a read: the byte read is the answer (a posted write was answered when it started) */
                if (!x_post)
                begin
                    snap_rdata <= {24'd0, x_dout};
                    snap_ack   <= sreq_s[1];
                end
            end
        end
/* a new command */
        else if (sreq_s[1] != snap_ack)
        begin
            if ((snap_cmd == SNAP_MRD) || (snap_cmd == SNAP_MWR))
            begin
                x_busy <= 1'b1;
/* a new access */
                x_tgl  <= !x_tgl;
                x_we   <= (snap_cmd == SNAP_MWR);
/* a write is answered at once: the link's next byte (1 us later) waits only for this one */
                if (snap_cmd == SNAP_MWR)
                begin
                    x_post   <= 1'b1;
                    snap_ack <= sreq_s[1];
                end
                x_addr <= {l_mctl[PAGE_BITS-1:0], snap_addr};
/* the byte to write */
                x_din  <= snap_wdata[7:0];
            end
            else
            begin
/* unknown commands answer 0 */
                snap_rdata <= 32'd0;
                snap_ack   <= sreq_s[1];
            end
        end
    end

/* ---- the computer ---- */
wire [3:0]  vr, vg, vb;
wire        vhs, vvs, vact;
wire [15:0] audio;
/* the computer */
dk_soc #(.BOOT_HEX("rtl/dk_boot.hex")) u_soc (
    .clk      (clk),
    .rst_n    (rst_n),
    .clk_sd   (clk_sd),
    .rst_sd_n (rst_sd_n),
    .pclk     (pclk),
    .prst_n   (prst_n),
    .mctl     (l_mctl),
    .mbox     (mbox),
    .mbox_clr (l_mclr_we && l_mclr[ST_MBOX]),
    .x_tgl    (x_tgl),
    .x_we     (x_we),
    .x_addr   (x_addr),
    .x_din    (x_din),
    .x_done   (x_done),
    .x_dout   (x_dout),
    .keys     (kb_raw),
    .pads     ({u7_six2, u7_six1, u7_md2, u7_md1, u7_btn2, u7_btn1}),
    .joys     ({j2, j1}),
    .osd_on   (l_osd_on),
    .f_dclk   (f_dclk),
    .f_ncs    (f_ncs),
    .f_mosi   (f_mosi),
    .f_miso   (f_miso),
    .sd_cke   (DRAM_CKE),
    .sd_cs_n  (DRAM_CS_N),
    .sd_ras_n (DRAM_RAS_N),
    .sd_cas_n (DRAM_CAS_N),
    .sd_we_n  (DRAM_WE_N),
    .sd_ba    (DRAM_BA),
    .sd_a     (DRAM_ADDR),
    .sd_dqm   ({DRAM_UDQM, DRAM_LDQM}),
    .sd_dq_o  (dq_o),
    .sd_dq_oe (dq_oe),
    .sd_dq_i  (DRAM_DQ),
    .vga_r    (vr),
    .vga_g    (vg),
    .vga_b    (vb),
    .vga_hs   (vhs),
    .vga_vs   (vvs),
    .vga_act  (vact),
    .audio    (audio)
);

/* ---- sound: the sigma-delta audio pin (12 bits, offset binary), Bluetooth I2S ---- */
wire audio_pin;
sd_dac #(.W(12)) u_dac (
    .clk   (clk),
    .rst_n (rst_n),
    .din   ({!audio[15], audio[14:4]}),
    .dout  (audio_pin)
);
dm_i2s u_i2s (
    .clk      (clk),
    .rst_n    (rst_n),
    .sample   (audio),
    .i2s_bclk (BT_BCLK),
    .i2s_lrck (BT_LRCK),
    .i2s_data (BT_DATA)
);
/* the audio pin */
assign AUDIO_AY   = audio_pin;
/* no beeper */
assign AUDIO_BEEP = 1'b0;

/* ---- video: the picture -> the OSD -> VGA ---- */
wire [3:0] or_, og, ob;
wire       ohs, ovs;
c64_video #(.FONT_HEX("../../AMenu/ep4_ce15/rtl/menu_font.hex")) u_osd (
    .clk       (pclk),
    .red       ({vr, 2'b00}),
    .green     ({vg, 2'b00}),
    .blue      ({vb, 2'b00}),
    .hsync     (vhs),
    .vsync     (vvs),
    .active    (vact),
    .osd_wclk  (clk),
    .osd_we    (osd_we),
    .osd_waddr (osd_addr),
    .osd_wdata (osd_data),
    .osd_on    (l_osd_on),
    .osd_full  (l_osd_full),
    .vga_r     (or_),
    .vga_g     (og),
    .vga_b     (ob),
    .vga_hs    (ohs),
    .vga_vs    (ovs)
);

/* Syncs off for 2 s after the start (as the other machines): the monitor first sees the mode */
/* with a picture (the ESP32's file list), so its auto-adjust finds the picture's edges */
localparam [24:0] SP_RUN = 25'd25_000_000;
reg  [2:0]  run_s = 3'd0;
reg  [24:0] sp_cnt = 25'd0;
reg         sp_off = 1'b1;
/* the syncs come 2 s after the video */
always @(posedge ruclk)
begin
    run_s <= {run_s[1:0], prst_n};
/* the video does not run yet: syncs off */
    if (!run_s[2])
    begin
        sp_cnt <= 25'd0;
        sp_off <= 1'b1;
    end
/* counting */
    else if (sp_cnt != SP_RUN)
    begin
        sp_cnt <= sp_cnt + 25'd1;
    end
    else
    begin
        sp_off <= 1'b0;
    end
end
/* the syncs' flag in the pixel domain */
reg [1:0] sp_s = 2'b11;
/* the I/O registers of the VGA pins */
always @(posedge pclk)
begin
    sp_s   <= {sp_s[0], sp_off};
    VGA_R  <= sp_s[1] ? 4'd0 : or_;
/* green */
    VGA_G  <= sp_s[1] ? 4'd0 : og;
    VGA_B  <= sp_s[1] ? 4'd0 : ob;
/* off: the syncs keep their level */
    if (!sp_s[1])
    begin
        VGA_HS <= ohs;
        VGA_VS <= ovs;
    end
end

/* LED (active low): on from 2.7 s after the start */
assign LEDR = up_cnt[25];

endmodule

`default_nettype wire
