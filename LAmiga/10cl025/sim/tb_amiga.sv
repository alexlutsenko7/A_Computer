/* tb_amiga -- LAmiga whole-machine simulation (Questa): the board top level with the Minimig core, */
/* the SDRAM model, and the ESP32's link frames as the firmware sends them (ESP32/v2/src/amiga.cpp): */
/* the core's version through the SPI tunnel, the machine held, set up, a small 68000 program put in */
/* place of the Kickstart, released. The program blinks the power LED; the time between the LED's */
/* changes and the CPU's bus cycles are reported. */
/* The PLLs are replaced: amiga_clk makes its own clocks with SOC_SIM, next_pll2 / altremote_update */
/* are stubs below. */
`timescale 1ns/1ps
`default_nettype none

module tb_amiga;

/* link: 8 MHz SPI, gaps */
localparam real SPI_HALF = 62.5;
/* the test program's delay count (d1) and how many LED changes are awaited */
localparam [15:0] DELAY = 16'h0010;
localparam integer LED_CHANGES = 6;

reg         clk50 = 1'b0;
reg         esp_sck = 1'b0, esp_mosi = 1'b0, esp_cs_n = 1'b1;
wire        esp_miso, esp_irq;
wire [12:0] dram_a;
wire [1:0]  dram_ba;
wire        dram_cas_n, dram_cke, dram_clk, dram_cs_n, dram_ldqm, dram_ras_n, dram_udqm, dram_we_n;
wire [15:0] dram_dq;
wire [3:0]  vga_r, vga_g, vga_b;
wire        vga_hs, vga_vs, ledr, audio_ay, audio_beep, pad1_sel, pad2_sel, bt_data, bt_tx;
/* answers of a frame */
reg  [7:0]  rx [0:4199];
integer     n_led;
real        t_led;

always #10 clk50 = !clk50;

LAmiga dut (
    .CLOCK_50     (clk50),
    .RESET_N      (1'b1),
    .KEY1         (1'b1),
    .LEDR         (ledr),
    .DRAM_ADDR    (dram_a),
    .DRAM_BA      (dram_ba),
    .DRAM_CAS_N   (dram_cas_n),
    .DRAM_CKE     (dram_cke),
    .DRAM_CLK     (dram_clk),
    .DRAM_CS_N    (dram_cs_n),
    .DRAM_DQ      (dram_dq),
    .DRAM_LDQM    (dram_ldqm),
    .DRAM_RAS_N   (dram_ras_n),
    .DRAM_UDQM    (dram_udqm),
    .DRAM_WE_N    (dram_we_n),
    .VGA_R        (vga_r),
    .VGA_G        (vga_g),
    .VGA_B        (vga_b),
    .VGA_HS       (vga_hs),
    .VGA_VS       (vga_vs),
    .KB_OUT       (1'b1),
    .KB_IN        (1'b1),
    .ESP_SCK      (esp_sck),
    .ESP_MOSI     (esp_mosi),
    .ESP_CS_N     (esp_cs_n),
    .ESP_MISO     (esp_miso),
    .ESP_IRQ      (esp_irq),
    .AUDIO_AY     (audio_ay),
    .AUDIO_BEEP   (audio_beep),
    .JOY1_UP_N    (1'b1),
    .JOY1_DOWN_N  (1'b1),
    .JOY1_LEFT_N  (1'b1),
    .JOY1_RIGHT_N (1'b1),
    .JOY1_FIRE_N  (1'b1),
    .JOY2_UP_N    (1'b1),
    .JOY2_DOWN_N  (1'b1),
    .JOY2_LEFT_N  (1'b1),
    .JOY2_RIGHT_N (1'b1),
    .JOY2_FIRE_N  (1'b1),
    .PAD1_N       (6'h3F),
    .PAD2_N       (6'h3F),
    .PAD1_SEL     (pad1_sel),
    .PAD2_SEL     (pad2_sel),
    .BT_BCLK      (1'b0),
    .BT_LRCK      (1'b0),
    .BT_DATA      (bt_data),
    .BT_TX        (bt_tx),
    .BT_RX        (1'b1)
);

am_sdram_model u_mem (
    .clk   (dram_clk),
    .cke   (dram_cke),
    .cs_n  (dram_cs_n),
    .ras_n (dram_ras_n),
    .cas_n (dram_cas_n),
    .we_n  (dram_we_n),
    .ba    (dram_ba),
    .a     (dram_a),
    .dqm   ({dram_udqm, dram_ldqm}),
    .dq    (dram_dq)
);

/* one SPI byte, mode 0; MISO taken at the falling edge (as the ESP32 does, late in the bit) */
task automatic spi_byte(input [7:0] tx, output [7:0] r);
    integer k;
begin
    r = 8'h00;
    for (k = 7; k >= 0; k = k - 1)
    begin
        esp_mosi = tx[k];
        #(SPI_HALF);
        esp_sck = 1'b1;
        #(SPI_HALF);
        r = {r[6:0], esp_miso};
        esp_sck = 1'b0;
    end
end
endtask

/* a frame of n bytes from tx[] */
reg [7:0] tx [0:4199];
task automatic frame(input integer n);
    integer k;
    reg [7:0] r;
begin
    esp_cs_n = 1'b0;
    #1000;
    for (k = 0; k < n; k = k + 1)
    begin
        spi_byte(tx[k], r);
        rx[k] = r;
    end
    #1000;
    esp_cs_n = 1'b1;
    #2000;
end
endtask

/* register write */
task automatic link_wr(input [7:0] reg_a, input [31:0] v);
begin
    tx[0] = 8'h01; tx[1] = reg_a;
    tx[2] = v[31:24]; tx[3] = v[23:16]; tx[4] = v[15:8]; tx[5] = v[7:0];
    frame(6);
end
endtask

/* register read */
task automatic link_rd(input [7:0] reg_a, output [31:0] v);
begin
    tx[0] = 8'h02; tx[1] = reg_a; tx[2] = 0; tx[3] = 0; tx[4] = 0; tx[5] = 0; tx[6] = 0;
    frame(7);
    v = {rx[3], rx[4], rx[5], rx[6]};
end
endtask

/* a transfer on the core's SPI bus (amiga_spi): bytes tx[1..n] (tx[0] = FLS command), answers */
/* rx[k + 3] for data byte k */
reg [31:0] cur_sel = 0;
reg [7:0]  tx_keep [0:4199];
task automatic mspi(input [31:0] sel, input integer n);
    integer k;
begin
    if (sel != cur_sel)
    begin
/* the register write uses the same buffer */
        for (k = 0; k <= n; k = k + 1)
        begin
            tx_keep[k] = tx[k];
        end
        link_wr(8'h48, sel);
        cur_sel = sel;
        for (k = 0; k <= n; k = k + 1)
        begin
            tx[k] = tx_keep[k];
        end
    end
    tx[0] = 8'h08;
    tx[n + 1] = 0; tx[n + 2] = 0;
    frame(n + 3);
/* the answers are kept: the register write that ends the chip select uses the same buffers */
    for (k = 0; k < n + 3; k = k + 1)
    begin
        tx_keep[k] = rx[k];
    end
    link_wr(8'h40, 32'h0000_0400);
    for (k = 0; k < n + 3; k = k + 1)
    begin
        rx[k] = tx_keep[k];
    end
end
endtask

/* a userio command with one byte */
task automatic osd8(input [7:0] c, input [7:0] d);
begin
    tx[1] = c; tx[2] = d;
    mspi(2, 2);
end
endtask

/* the test program (amiga.cpp g_aui8_test_rom with the delay DELAY) */
reg [7:0] rom [0:63];
initial
begin
    rom = '{8'h11, 8'h14, 8'h4E, 8'hF9, 8'h00, 8'hF8, 8'h00, 8'h08, 8'h13, 8'hFC, 8'h00, 8'h03, 8'h00, 8'hBF, 8'hE2, 8'h01,
            8'h13, 8'hFC, 8'h00, 8'h03, 8'h00, 8'hBF, 8'hE0, 8'h01, 8'h22, 8'h3C, 8'h00, 8'h00, DELAY[15:8], DELAY[7:0], 8'h53, 8'h81,
            8'h66, 8'hFC, 8'h13, 8'hFC, 8'h00, 8'h01, 8'h00, 8'hBF, 8'hE0, 8'h01, 8'h22, 8'h3C, 8'h00, 8'h00, DELAY[15:8], DELAY[7:0],
            8'h53, 8'h81, 8'h66, 8'hFC, 8'h60, 8'hDA, 8'h4E, 8'h71, 8'h4E, 8'h71, 8'h4E, 8'h71, 8'h4E, 8'h71, 8'h4E, 8'h71};
end

/* the Kickstart file (work/kick.rom, 512 KB) into the model's memory at F80000 */
task automatic load_kick();
    integer fd, k;
    reg [7:0] b [0:524287];
begin
    fd = $fopen("kick.rom", "rb");
    k = $fread(b, fd);
    $fclose(fd);
    $display("%t Kickstart: %0d bytes loaded into the SDRAM model", $time, k);
    for (k = 0; k < 262144; k = k + 1)
    begin
        u_mem.mem[{2'b00, 13'h1E00 + k[20:9], k[8:0]}] = {b[2 * k], b[2 * k + 1]};
    end
end
endtask

/* a memory write of the program at addr */
task automatic put_rom(input [31:0] addr);
    integer k;
begin
    tx[1] = 8'h1C; tx[2] = addr[7:0]; tx[3] = addr[15:8]; tx[4] = addr[23:16]; tx[5] = addr[31:24];
    for (k = 0; k < 64; k = k + 1)
    begin
        tx[6 + k] = rom[k];
    end
    mspi(2, 69);
end
endtask

/* the core's reset and halt lines */
always @(dut.u_minimig.USERIO1.osd1.cpuhlt or dut.u_minimig.USERIO1.osd1.cpurst or dut.u_minimig.USERIO1.osd1.usrrst or dut.tg68_rst or dut.u_minimig.reset)
begin
    $display("%t   hlt=%b cpurst=%b usrrst=%b tg68_rst=%b reset=%b", $time, dut.u_minimig.USERIO1.osd1.cpuhlt,
             dut.u_minimig.USERIO1.osd1.cpurst, dut.u_minimig.USERIO1.osd1.usrrst, dut.tg68_rst, dut.u_minimig.reset);
end

/* the link's error flag: why it is set (a byte while busy = dropped; an answer not ready = late) */
integer n_err = 0;
always @(posedge dut.clk56)
begin
    if (!dut.u_tape.u_link.err && $time > 1us && n_err < 20)
    begin
        if (dut.u_tape.u_link.rx_stb && dut.u_tape.u_link.busy && dut.u_tape.u_link.cmd == 8'h08)
        begin
            $display("%t LINK ERR: FLS byte while busy (dropped)", $time);
            n_err = n_err + 1;
        end
    end
end
always @(posedge dut.u_tape.u_link.err)
begin
    $display("%t LINK err flag set (busy=%b mrd_ok=%b nb=%0d)", $time, dut.u_tape.u_link.busy, dut.u_tape.u_link.mrd_ok,
             dut.u_tape.u_link.nb);
end

/* the LED's changes */
reg led_q = 1'b0;
initial
begin
    n_led = 0;
    t_led = 0.0;
end
always @(dut.m_led)
begin
    $display("%t LED -> %b  (%0.1f us since the last change)", $time, dut.m_led, ($realtime - t_led) / 1000.0);
    t_led = $realtime;
    n_led = n_led + 1;
end

integer n_as = 0;
/* signals inside the VHDL CPU (Questa signal spy) */
logic        spy_wr, spy_clkena, spy_kreset, spy_nreset;
logic        spy_trapmake, spy_t_priv, spy_t_ill, spy_t_1111, spy_t_1010, spy_t_addr, spy_t_berr, spy_t_trap;
logic [31:0] spy_exe_pc, spy_vec;
logic [15:0] spy_opcode;
logic [1:0]  spy_sstate;
logic [31:0] spy_pc;
initial
begin
    $init_signal_spy("/tb_amiga/dut/u_cpu/wr", "/tb_amiga/spy_wr");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/trapmake", "/tb_amiga/spy_trapmake");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/trap_priv", "/tb_amiga/spy_t_priv");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/trap_illegal", "/tb_amiga/spy_t_ill");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/trap_1111", "/tb_amiga/spy_t_1111");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/trap_1010", "/tb_amiga/spy_t_1010");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/trap_addr_error", "/tb_amiga/spy_t_addr");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/trap_berr", "/tb_amiga/spy_t_berr");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/trap_trap", "/tb_amiga/spy_t_trap");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/exe_pc", "/tb_amiga/spy_exe_pc");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/opcode", "/tb_amiga/spy_opcode");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/trap_vector", "/tb_amiga/spy_vec");
    $init_signal_spy("/tb_amiga/dut/u_cpu/clkena", "/tb_amiga/spy_clkena");
    $init_signal_spy("/tb_amiga/dut/u_cpu/S_state", "/tb_amiga/spy_sstate");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/Reset", "/tb_amiga/spy_kreset");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/nReset", "/tb_amiga/spy_nreset");
    $init_signal_spy("/tb_amiga/dut/u_cpu/pf68K_Kernel_inst/TG68_PC", "/tb_amiga/spy_pc");
end

/* the video output's measurements (OSD placement), every 10 ms (VIDEO) */
`ifdef VIDEO
initial
begin
    forever
    begin
        #(10ms);
        $display("%t VIDEO hlen %0d hs_len %0d vlen %0d vs_len %0d osd_x0 %0d osd_y0 %0d hs_n %b vs_n %b",
                 $time, dut.u_video.hlen, dut.u_video.hs_len, dut.u_video.vlen, dut.u_video.vs_len,
                 dut.u_video.osd_x0, dut.u_video.osd_y0, dut.m_hs, dut.m_vs);
    end
end
always @(negedge dut.m_vs) if ($time > 40ms && $time < 41ms) $display("%t vsync falls", $time);
always @(posedge dut.m_vs) if ($time > 40ms && $time < 41ms) $display("%t vsync rises", $time);
`endif

/* where the program is, every 2 ms (KICK) */
`ifdef KICK
initial
begin
    #(1ms);
    forever
    begin
        #(5ms);
        $display("%t   PC %08h  LED %b", $time, spy_exe_pc, dut.m_led);
    end
end
`endif

/* every exception the CPU makes: where, which instruction, which kind */
integer n_trap = 0;
logic   trap_q = 1'b0;
always @(posedge dut.clk_114)
begin
    trap_q <= spy_trapmake;
    if (spy_trapmake && !trap_q && n_trap < 60)
    begin
        $display("%t TRAP pc %08h opcode %04h vec %08h priv %b ill %b lineF %b lineA %b addr %b berr %b trap %b", $time,
                 spy_exe_pc, spy_opcode, spy_vec, spy_t_priv, spy_t_ill, spy_t_1111, spy_t_1010, spy_t_addr, spy_t_berr, spy_t_trap);
        n_trap = n_trap + 1;
    end
end

/* the CPU's clock enable and wrapper state around the first cycles */
initial
begin
    #368us;
    repeat (24)
    begin
        @(posedge dut.clk_114);
        $display("%t   ena28=%b rd=%b wr7=%b as=%b rw=%b dtack=%b state=%b | wr=%b clkena=%b S=%b kreset=%b nreset=%b pc=%h",
                 $time, dut.tg68_ena28, dut.tg68_ena7RD, dut.tg68_ena7WR, dut.tg68_as, dut.tg68_rw,
                 dut.tg68_dtack, dut.tg68_cpustate, spy_wr, spy_clkena, spy_sstate, spy_kreset, spy_nreset, spy_pc);
    end
end

/* the userio host writes (the Kickstart upload) */
integer n_host = 0;
integer n_hcs = 0;
always @(posedge dut.u_minimig.host_cs)
begin
    if (n_hcs < 5)
    begin
        $display("%t HOST cs adr %06h", $time, {dut.u_minimig.host_adr[23:1], 1'b0});
        n_hcs = n_hcs + 1;
    end
end
always @(posedge dut.u_minimig.USERIO1.osd1.rx)
begin
    if (1 == 0)
    begin
        $display("%t OSD rx byte %h cmd %b cmd_dat %h dat_cnt %0d memsel %b toggle %b fifo_empty %b",
                 $time, dut.u_minimig.USERIO1.osd1.wrdat, dut.u_minimig.USERIO1.osd1.cmd, dut.u_minimig.USERIO1.osd1.cmd_dat,
                 dut.u_minimig.USERIO1.osd1.dat_cnt, dut.u_minimig.USERIO1.osd1.spi_mem_write_sel,
                 dut.u_minimig.USERIO1.osd1.mem_toggle, dut.u_minimig.USERIO1.osd1.wr_fifo_empty);
    end
end
always @(posedge dut.clk_28)
begin
    if (dut.u_minimig.host_cs && dut.u_minimig.host_ack && n_host < 12)
    begin
        $display("%t HOST write adr %06h data %04h we %b bs %b", $time, {dut.u_minimig.host_adr[23:1], 1'b0},
                 dut.u_minimig.host_wdat, dut.u_minimig.host_we, dut.u_minimig.host_bs);
        n_host = n_host + 1;
    end
end

/* the data the CPU reads (at the end of each read cycle) */
always @(posedge dut.tg68_as)
begin
    if (n_as < 4 && dut.tg68_rst && dut.tg68_rw)
    begin
        $display("%t     read data %04h", $time, dut.tg68_dat_in);
    end
end

/* the CPU's bus cycles (address strobe) after release: the first ones are listed */
always @(negedge dut.tg68_as)
begin
    if (n_as < 4 && dut.tg68_rst)
    begin
        $display("%t CPU bus cycle %0d: addr %08h %s state %b uds/lds %b%b dout %04h", $time, n_as, dut.tg68_adr,
                 dut.tg68_rw ? "read " : (dut.tg68_rw === 1'b0 ? "write" : "rw=X "), dut.tg68_cpustate, dut.tg68_uds, dut.tg68_lds, dut.tg68_dat_out);
        n_as = n_as + 1;
    end
end

/* The CPU's reset output (TG68K: 0 only while it executes RESET) starts undefined in the VHDL */
/* simulation, where the FPGA's flip-flops start at 0; it is held at 1 here (the test program has no RESET) */
initial
begin
    force dut.tg68_nrst_out = 1'b1;
end

/* the sequence */
reg [31:0] v;
integer    t0;
initial
begin
    #20000;
    link_rd(8'h00, v);
    $display("%t core ID %08h", $time, v);
    if (v != 32'h414D_0001)
    begin
        $display("FAIL: core ID");
        $finish;
    end
/* the core's version through the tunnel (its beta flag reads 0 in the simulation: the core's */
/* combinational version mux is not evaluated at time 0 with the registers forced to 0) */
    tx[1] = 8'h88; tx[2] = 0; tx[3] = 0; tx[4] = 0; tx[5] = 0;
    mspi(2, 5);
    $display("%t core version %0d.%0d.%0d beta %0d  (frame %h %h %h %h %h %h %h %h)", $time, rx[5], rx[6], rx[7], rx[4],
             rx[0], rx[1], rx[2], rx[3], rx[4], rx[5], rx[6], rx[7]);
    if (rx[5] != 1 || rx[6] != 2 || rx[7] != 3)
    begin
        $display("FAIL: version");
        $finish;
    end
/* held, set up, the program, released (as amiga.cpp "amiga test") */
    osd8(8'h08, 8'h07);
    osd8(8'h08, 8'h06);
/* the core's own reset lasts 4 frames (80 ms) and drops memory writes meanwhile; the firmware waits */
/* 250 ms here; the simulation ends that reset at once */
    #20000;
    force dut.u_minimig.CONTROL1.rst_cnt = 3'd4;
    #1000;
    release dut.u_minimig.CONTROL1.rst_cnt;
    #2000;
    osd8(8'h14, 8'h02);
    osd8(8'h04, 8'h10);
    osd8(8'h24, 8'h33);
`ifdef KICK
/* the Kickstart straight into the SDRAM model (as amiga.cpp would upload it): F80000 = bank 0, row 0x1E00; */
/* 68020 with the fast Kickstart path (the simulation's copy skips the ROM checksum loop: run_sim.sh's caller */
/* patches work/kick.rom) */
    load_kick();
    osd8(8'h04, 8'h10);
    osd8(8'h14, 8'h0A);
`else
    put_rom(32'h00F8_0000);
    put_rom(32'h00E0_0000);
`endif
    osd8(8'h08, 8'h03);
    osd8(8'h08, 8'h00);
    $display("%t released", $time);
/* the core's own reset waits 4 frames (80 ms): skipped here */
    #20000;
    force dut.u_minimig.CONTROL1.rst_cnt = 3'd4;
    #1000;
    release dut.u_minimig.CONTROL1.rst_cnt;
/* the LED blinks */
    t0 = $time;
`ifndef VIDEO
    wait (n_led >= LED_CHANGES);
`else
    #(50ms);
`endif
    $display("PASS: %0d LED changes", n_led);
    $finish;
end

/* the end of the time */
initial
begin
`ifdef KICK
    #(400ms);
`elsif VIDEO
    #(45ms);
`else
    #(4ms);
`endif
    $display("FAIL: timeout, %0d LED changes", n_led);
    $finish;
end

endmodule

/* ---- stubs for the parts the simulation does without ---- */

/* the loader's PLL: 56 MHz */
module next_pll2 (input wire inclk0, output reg c0 = 1'b0, output wire locked);
    always #8.929 c0 = !c0;
    assign locked = 1'b1;
endmodule

/* the remote update block: nothing */
module altremote_update #(
    parameter check_app_pof = "false",
    parameter config_device_addr_width = 24,
    parameter in_data_width = 24,
    parameter out_data_width = 29,
    parameter operation_mode = "remote"
)(
    input  wire        clock,
    input  wire        reset,
    input  wire        read_param,
    input  wire        write_param,
    input  wire [2:0]  param,
    input  wire [1:0]  read_source,
    input  wire [23:0] data_in,
    input  wire        reconfig,
    input  wire        reset_timer,
    input  wire        ctl_nupdt,
    output wire        busy,
    output wire [28:0] data_out
);
    assign busy = 1'b0;
    assign data_out = 29'd0;
endmodule

`default_nettype wire
