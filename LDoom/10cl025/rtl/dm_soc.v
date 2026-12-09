/* dm_soc -- LDoom: the computer that runs Doom (without PLLs and pins: what the testbench runs) */
/* */
/* CPU: VexRiscv RV32IM (../../../VEXRISCV/VexRiscv.v, unchanged): 4 KB instruction and data */
/* caches, Wishbone instruction and data buses, reset vector 0x10000000 (the boot ROM), the */
/* 140 Hz tick as its timer interrupt. clk = 56 MHz. */
/* Address map (sw/common/ldoom_hw.h): */
/* 0x0000_0000  SDRAM, 32 MB (cached)            -> dm_bus (clk_sd = 112 MHz) */
/* 0x8000_0000  the same SDRAM, not cached       -> dm_bus */
/* 0x1000_0000  boot ROM, 1 KB (rtl/dm_boot.hex, from sw/boot) */
/* 0xF000_0000  registers (below) */
/* other addresses read 0 and ignore writes. */
/* Registers (offsets as ldoom_hw.h R_*): ID, microseconds, control (restart), keyboard, pads, */
/* joysticks + OSD, frame address / frame counter, palette, sound FIFO, OPL2 FIFO, flash SPI, */
/* mailbox to the ESP32, the ESP32's control word, the tick, debug (ignored). A register write */
/* waits until the SDRAM write FIFO is empty: whatever the CPU wrote before is in the SDRAM */
/* when the video, the ESP32 or the sound sees the register change. */
`default_nettype none

module dm_soc #(
    parameter        BOOT_HEX     = "dm_boot.hex",
/* the CPU's first instruction (the testbench can start a program in the SDRAM directly) */
    parameter [31:0] RESET_VECTOR = 32'h1000_0000,
/* clocks per 140 Hz tick, minus 1 */
    parameter [18:0] TICK_CLKS    = 19'd399999
)(
    input  wire        clk,
    input  wire        rst_n,
    input  wire        clk_sd,
    input  wire        rst_sd_n,
    input  wire        pclk,
    input  wire        prst_n,

/* the ESP32: its control word (tape loader MCTL), the mailbox flag (MSTAT bit 0) and its clear */
    input  wire [31:0] mctl,
    output reg         mbox,
    input  wire        mbox_clr,
/* the ESP32's byte port into the SDRAM (toggle handshake) */
    input  wire        x_tgl,
    input  wire        x_we,
    input  wire [24:0] x_addr,
    input  wire [7:0]  x_din,
    output wire        x_done,
    output wire [7:0]  x_dout,

/* input: the keyboard's report, the pads (two x 12 buttons, Mega Drive / six-button flags), */
/* the DB9 joysticks (two x 5, 1 = pressed), the ESP32's screen is open */
    input  wire [31:0] keys,
    input  wire [27:0] pads,
    input  wire [9:0]  joys,
    input  wire        osd_on,

/* the configuration flash (flash_if) */
    output reg         f_dclk,
    output reg         f_ncs,
    output reg         f_mosi,
    input  wire        f_miso,

/* SDRAM */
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

/* picture (pclk) */
    output wire [3:0]  vga_r,
    output wire [3:0]  vga_g,
    output wire [3:0]  vga_b,
    output wire        vga_hs,
    output wire        vga_vs,
    output wire        vga_act,

/* sound: the mix (clk), signed */
    output wire [15:0] audio
);

/* the regions (address bits 31:28 = the word address's bits 29:26) */
localparam [3:0] RG_SDRAM = 4'h0;
localparam [3:0] RG_BOOT = 4'h1;
localparam [3:0] RG_UNCACHED = 4'h8;
localparam [3:0] RG_IO = 4'hF;
/* the registers' word offsets (byte offset / 4) */
localparam [3:0] W_ID = 4'h0;
localparam [3:0] W_USEC = 4'h1;
localparam [3:0] W_CTRL = 4'h2;
localparam [3:0] W_KEYS = 4'h3;
localparam [3:0] W_PADS = 4'h4;
localparam [3:0] W_JOYS = 4'h5;
localparam [3:0] W_VBASE = 4'h6;
localparam [3:0] W_PAL = 4'h7;
localparam [3:0] W_SFX = 4'h8;
localparam [3:0] W_OPL = 4'h9;
localparam [3:0] W_FLASH = 4'hA;
localparam [3:0] W_MBOX = 4'hB;
localparam [3:0] W_MCTL = 4'hC;
localparam [3:0] W_TICK = 4'hD;
/* the ID "LDM1" */
localparam [31:0] ID = 32'h314D_444C;
/* clocks per microsecond, minus 1 */
localparam [5:0]  US_CLKS = 6'd55;
/* the restart's length (clocks) */
localparam [4:0]  RESTART_CLKS = 5'd31;
/* the ESP32's control word: the CPU runs */
localparam integer MCTL_RUN = 31;
/* the flash: clocks per half DCLK period (minus 1), bits of a byte */
localparam [1:0]  FL_HALF = 2'd1;
localparam [3:0]  FL_BITS = 4'd8;

/* ---- the CPU ---- */
wire        ib_cyc, ib_stb, ib_we;
wire [29:0] ib_adr;
wire [31:0] ib_wdat;
/* the instruction bus never writes */
wire [3:0]  ib_sel;
wire [2:0]  ib_cti;
wire [1:0]  ib_bte;
/* its answer */
reg         ib_ack;
reg  [31:0] ib_rdat;
wire        db_cyc, db_stb, db_we;
/* the data bus */
wire [29:0] db_adr;
wire [31:0] db_wdat;
wire [3:0]  db_sel;
/* its burst kind */
wire [2:0]  db_cti;
wire [1:0]  db_bte;
reg         db_ack;
/* its answer */
reg  [31:0] db_rdat;
/* the CPU's reset: the machine's, the ESP32 holding it, a restart */
reg  [4:0]  rs_cnt;
wire        cpu_rst = !rst_n || !mctl[MCTL_RUN] || (rs_cnt != 5'd0);
reg         cpu_rst_q;
/* the tick interrupt */
reg         tick_on, tick_pend;

VexRiscv u_cpu (
    .externalResetVector    (RESET_VECTOR),
    .timerInterrupt         (tick_on && tick_pend),
    .softwareInterrupt      (1'b0),
    .externalInterruptArray (32'd0),
    .iBusWishbone_CYC       (ib_cyc),
    .iBusWishbone_STB       (ib_stb),
    .iBusWishbone_ACK       (ib_ack),
    .iBusWishbone_WE        (ib_we),
    .iBusWishbone_ADR       (ib_adr),
    .iBusWishbone_DAT_MISO  (ib_rdat),
    .iBusWishbone_DAT_MOSI  (ib_wdat),
    .iBusWishbone_SEL       (ib_sel),
    .iBusWishbone_ERR       (1'b0),
    .iBusWishbone_CTI       (ib_cti),
    .iBusWishbone_BTE       (ib_bte),
    .dBusWishbone_CYC       (db_cyc),
    .dBusWishbone_STB       (db_stb),
    .dBusWishbone_ACK       (db_ack),
    .dBusWishbone_WE        (db_we),
    .dBusWishbone_ADR       (db_adr),
    .dBusWishbone_DAT_MISO  (db_rdat),
    .dBusWishbone_DAT_MOSI  (db_wdat),
    .dBusWishbone_SEL       (db_sel),
    .dBusWishbone_ERR       (1'b0),
    .dBusWishbone_CTI       (db_cti),
    .dBusWishbone_BTE       (db_bte),
    .clk                    (clk),
    .reset                  (cpu_rst_q)
);
/* the reset, registered */
always @(posedge clk)
begin
    cpu_rst_q <= cpu_rst;
end

/* the regions of the two requests */
wire [3:0]  ib_rg = ib_adr[29:26];
wire [3:0]  db_rg = db_adr[29:26];
wire        ib_rom = (ib_rg == RG_BOOT);
/* the boot ROM, the registers, the SDRAM */
wire        db_rom = (db_rg == RG_BOOT);
wire        db_io  = (db_rg == RG_IO);
wire        db_mem = (db_rg == RG_SDRAM) || (db_rg == RG_UNCACHED);
/* the request of a bus while the CPU runs */
wire        ib_req = ib_cyc && ib_stb && !cpu_rst_q;
wire        db_req = db_cyc && db_stb && !cpu_rst_q;

/* ---- the SDRAM side ---- */
reg         tgl56 = 1'b0;
wire        b_ib_ack, b_db_ack, wf_empty;
wire [31:0] b_ib_dat, b_db_dat;
/* the frame fetch between the video and the SDRAM side */
wire        f_req, f_stb, f_done;
wire [24:0] f_addr;
wire [15:0] f_data;
/* the toggle that tells dm_bus where the clk edges are */
always @(posedge clk)
begin
    tgl56 <= !tgl56;
end

dm_bus u_bus (
    .clk_sd   (clk_sd),
    .rst_sd_n (rst_sd_n),
    .tgl56    (tgl56),
    .cpu_rst  (cpu_rst_q),
    .ib_stb   (ib_req && !ib_rom),
    .ib_adr   (ib_adr),
    .ib_ack   (b_ib_ack),
    .ib_dat   (b_ib_dat),
    .db_stb   (db_req && db_mem),
    .db_we    (db_we),
    .db_adr   (db_adr),
    .db_sel   (db_sel),
    .db_wdat  (db_wdat),
    .db_ack   (b_db_ack),
    .db_rdat  (b_db_dat),
    .wf_empty (wf_empty),
    .v_req    (f_req),
    .v_addr   (f_addr),
    .v_stb    (f_stb),
    .v_data   (f_data),
    .v_done   (f_done),
    .x_tgl    (x_tgl),
    .x_we     (x_we),
    .x_addr   (x_addr),
    .x_din    (x_din),
    .x_done   (x_done),
    .x_dout   (x_dout),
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

/* ---- boot ROM: two read ports (instruction and data bus) ---- */
reg  [31:0] rom [0:255];
initial $readmemh(BOOT_HEX, rom);
reg  [31:0] rom_qi, rom_qd;
/* the ROM's answers */
reg         rom_ai, rom_ad;
always @(posedge clk)
begin
/* one beat per two clocks */
    rom_qi <= rom[ib_adr[7:0]];
    rom_qd <= rom[db_adr[7:0]];
    rom_ai <= ib_req && ib_rom && !rom_ai;
/* the data bus's answer */
    rom_ad <= db_req && db_rom && !rom_ad;
end

/* ---- registers ---- */
reg         io_ack;
reg  [31:0] io_q;
reg         other_ack;
/* the counters */
reg  [5:0]  us_div;
reg  [31:0] usec;
reg  [18:0] tick_cnt;
/* the flash shifter */
reg         fl_busy;
reg  [7:0]  fl_sr;
reg  [3:0]  fl_bit;
/* the flash's DCLK divider and phase */
reg  [1:0]  fl_div;
reg         fl_ph;
/* video and sound ports */
reg         vb_we, pal_we, sfx_we, opl_we;
reg  [31:0] io_wd;
wire        vb_pending;
/* frames shown */
wire [15:0] frames;
wire [11:0] sfx_free;
wire        opl_full;
/* the register addressed, the access's turn (a write waits for the FIFO to be empty) */
wire [3:0]  io_reg = db_adr[3:0];
wire        io_go = db_req && db_io && !io_ack && (!db_we || wf_empty);

always @(posedge clk or negedge rst_n)
/* reset: all registers at their start values */
    if (!rst_n)
    begin
        io_ack    <= 1'b0;
        io_q      <= 32'd0;
/* no answer */
        other_ack <= 1'b0;
        us_div    <= 6'd0;
        usec      <= 32'd0;
/* the tick */
        tick_cnt  <= 19'd0;
        tick_on   <= 1'b0;
        tick_pend <= 1'b0;
/* no restart */
        rs_cnt    <= 5'd0;
        mbox      <= 1'b0;
        fl_busy   <= 1'b0;
/* the flash idle */
        fl_sr     <= 8'd0;
        fl_bit    <= 4'd0;
        fl_div    <= 2'd0;
/* its phase */
        fl_ph     <= 1'b0;
        f_dclk    <= 1'b0;
        f_ncs     <= 1'b1;
/* MOSI low */
        f_mosi    <= 1'b0;
        vb_we     <= 1'b0;
        pal_we    <= 1'b0;
/* no strobes */
        sfx_we    <= 1'b0;
        opl_we    <= 1'b0;
        io_wd     <= 32'd0;
    end
    else
    begin
/* one-clock strobes */
        vb_we  <= 1'b0;
        pal_we <= 1'b0;
        sfx_we <= 1'b0;
/* the OPL2's */
        opl_we <= 1'b0;
        io_ack <= io_go;
        io_wd  <= db_wdat;
/* an address of no region: answered with 0 */
        other_ack <= db_req && !db_io && !db_rom && !db_mem && !other_ack;
/* microseconds; the tick */
        if (us_div == US_CLKS)
        begin
            us_div <= 6'd0;
            usec   <= usec + 32'd1;
        end
        else
        begin
/* counting */
            us_div <= us_div + 6'd1;
        end
        if (tick_cnt == TICK_CLKS)
        begin
            tick_cnt  <= 19'd0;
/* 140 times a second */
            tick_pend <= 1'b1;
        end
        else
        begin
            tick_cnt <= tick_cnt + 19'd1;
        end
/* the restart counts down; the ESP32 clears the mailbox */
        if (rs_cnt != 5'd0)
        begin
            rs_cnt <= rs_cnt - 5'd1;
        end
        if (mbox_clr)
        begin
/* the ESP32 has answered */
            mbox <= 1'b0;
        end
/* a read */
        if (io_go && !db_we)
        begin
            case (io_reg)
                W_ID:    io_q <= ID;
/* the time */
                W_USEC:  io_q <= usec;
                W_KEYS:  io_q <= keys;
                W_PADS:  io_q <= {4'd0, pads};
/* the joysticks and the OSD */
                W_JOYS:  io_q <= {15'd0, osd_on, 6'd0, joys};
                W_VBASE: io_q <= {vb_pending, 15'd0, frames};
                W_SFX:   io_q <= {20'd0, sfx_free};
/* the OPL2 FIFO */
                W_OPL:   io_q <= {31'd0, opl_full};
                W_FLASH: io_q <= {fl_busy, 23'd0, fl_sr};
                W_MBOX:  io_q <= {31'd0, mbox};
/* the ESP32's word */
                W_MCTL:  io_q <= mctl;
                W_TICK:  io_q <= {31'd0, tick_pend};
                default: io_q <= 32'd0;
            endcase
        end
/* a write */
        if (io_go && db_we)
        begin
            case (io_reg)
                W_CTRL:
/* bit 31: restart the CPU */
                    if (db_wdat[31])
                    begin
                        rs_cnt <= RESTART_CLKS;
                    end
                W_VBASE: vb_we  <= 1'b1;
/* the palette */
                W_PAL:   pal_we <= 1'b1;
                W_SFX:   sfx_we <= 1'b1;
                W_OPL:   opl_we <= 1'b1;
/* the flash */
                W_FLASH:
                begin
/* chip select; a byte to shift */
                    f_ncs <= !db_wdat[8];
                    if (db_wdat[9])
                    begin
                        fl_busy <= 1'b1;
/* the byte to shift */
                        fl_sr   <= db_wdat[7:0];
                        fl_bit  <= FL_BITS;
                        fl_div  <= FL_HALF;
/* the low half first */
                        fl_ph   <= 1'b0;
                        f_mosi  <= db_wdat[7];
                    end
                end
                W_MBOX:
/* a request to the ESP32 */
                    if (db_wdat[0])
                    begin
                        mbox <= 1'b1;
                    end
                W_TICK:
                begin
/* the tick on / off */
                    tick_on <= db_wdat[0];
                    if (db_wdat[1])
                    begin
                        tick_pend <= 1'b0;
                    end
                end
/* no other register is written */
                default: io_q <= io_q;
            endcase
        end
/* the flash byte: DCLK low half, high half (MISO taken at its end), 8 times; SPI mode 0 */
        if (fl_busy)
        begin
            if (fl_div != 2'd0)
            begin
                fl_div <= fl_div - 2'd1;
            end
            else
            begin
/* the next half */
                fl_div <= FL_HALF;
                fl_ph  <= !fl_ph;
                if (!fl_ph)
                begin
/* the rising edge */
                    f_dclk <= 1'b1;
                end
                else
                begin
/* the end of the high half: the bit in, the next bit out */
                    f_dclk <= 1'b0;
                    fl_sr  <= {fl_sr[6:0], f_miso};
                    f_mosi <= fl_sr[6];
/* one bit less */
                    fl_bit <= fl_bit - 4'd1;
                    if (fl_bit == 4'd1)
                    begin
                        fl_busy <= 1'b0;
                    end
                end
            end
        end
    end

/* ---- answers to the CPU ---- */
always @(*)
begin
    ib_ack  = ib_rom ? rom_ai : b_ib_ack;
    ib_rdat = ib_rom ? rom_qi : b_ib_dat;
/* the data bus: by region */
    db_ack  = db_io ? io_ack : (db_rom ? rom_ad : (db_mem ? b_db_ack : other_ack));
    db_rdat = db_io ? io_q : (db_rom ? rom_qd : (db_mem ? b_db_dat : 32'd0));
end

/* ---- video ---- */
dm_video u_video (
    .clk        (clk),
    .rst_n      (rst_n),
    .vb_we      (vb_we),
    .vb_addr    (io_wd[24:0]),
    .vb_pending (vb_pending),
    .frames     (frames),
    .pal_we     (pal_we),
    .pal_index  (io_wd[31:24]),
    .pal_rgb    (io_wd[23:0]),
    .clk_sd     (clk_sd),
    .rst_sd_n   (rst_sd_n),
    .f_req      (f_req),
    .f_addr     (f_addr),
    .f_stb      (f_stb),
    .f_data     (f_data),
    .f_done     (f_done),
    .pclk       (pclk),
    .prst_n     (prst_n),
    .r          (vga_r),
    .g          (vga_g),
    .b          (vga_b),
    .hsync      (vga_hs),
    .vsync      (vga_vs),
    .active     (vga_act)
);

/* ---- sound ---- */
dm_audio u_audio (
    .clk      (clk),
    .rst_n    (rst_n),
    .sfx_we   (sfx_we),
    .sfx_data (io_wd[15:0]),
    .sfx_free (sfx_free),
    .opl_we   (opl_we),
    .opl_data (io_wd[8:0]),
    .opl_full (opl_full),
    .mix      (audio)
);

endmodule

`default_nettype wire
