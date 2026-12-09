/* tb_ldoom -- LDoom: the computer (dm_soc) with the SDRAM and flash models (Questa) */
/* */
/* Default: the boot ROM copies the self-test (sw/test, test_rom.mem) from the flash model and */
/* starts it; the test prints PASS / FAIL through the debug register, which this bench shows. */
/* +define+DOOM: the Doom program (ldoom.bin) and a WAD (wad.bin) are put straight into the SDRAM */
/* model, the CPU starts at the program; the run shows Doom's start-up messages and writes the */
/* picture shown at the end (frame.ppm, from the video output). +define+RUN_MS=n: run length. */
`timescale 1ns/1ps
`default_nettype none

module tb_ldoom;

/* half periods: clk_sd 112 MHz (clk = half of it, same edges), pclk 25.208 MHz */
localparam realtime HSD = 4.4643;
localparam realtime HPX = 19.835;
localparam real T_CK = 2 * HSD;
/* pin delays (as the other machines' benches) */
localparam real TCO = 4.0;
localparam real TBACK = 0.5;
localparam real SD_SHIFT = 1.339;
/* reset time; the DQM pins off */
localparam integer RST_NS = 300;
localparam integer DQM_OFF = 3;
/* the debug register's word, the ESP32 control word (run, WAD) */
localparam [3:0]  W_DEBUG = 4'hE;
localparam [31:0] MCTL_RUN = 32'h8000_0000;
localparam [31:0] MCTL_WAD = 32'h4000_0000;
/* the WAD's place and its description (ldoom_hw.h) */
localparam [24:0] WAD_BASE = 25'h0C00000;
localparam [24:0] WADINFO = 25'h0BFF000;
localparam integer WAD_MAX = 5000000;
localparam integer PROG_MAX = 1048576;
/* the picture: 640 x 480, the first line of the 400 picture lines */
localparam integer PIC_W = 640;
localparam integer PIC_H = 400;
localparam integer PIC_TOP = 40;
`ifndef RUN_MS
`define RUN_MS 3
`endif
`ifdef DOOM
localparam [31:0] RESET_VECTOR = 32'h0000_0000;
localparam [18:0] TICK_CLKS = 19'd399999;
`else
localparam [31:0] RESET_VECTOR = 32'h1000_0000;
localparam [18:0] TICK_CLKS = 19'd3999;
`endif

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
reg [31:0] mctl = MCTL_RUN;
/* the ESP32's answer to the mailbox (one clock) */
reg        mbox_clr = 1'b0;
wire       mbox;

/* the computer */
wire        cke, cs_n, ras_n, cas_n, we_n, dq_oe;
wire [1:0]  ba, dqm;
wire [12:0] a;
wire [15:0] dq_o;
reg  [15:0] dq_i = 16'd0;
wire        f_dclk, f_ncs, f_mosi;
/* the flash's data line floats while the flash does not drive it: pulled up */
tri1        f_miso;
wire [3:0]  vr, vg, vb;
wire        vhs, vvs, vact;
wire [15:0] audio;
dm_soc #(.BOOT_HEX("../../rtl/dm_boot.hex"), .RESET_VECTOR(RESET_VECTOR), .TICK_CLKS(TICK_CLKS)) u_soc (
    .clk(clk), .rst_n(rst_n), .clk_sd(clk_sd), .rst_sd_n(rst_n), .pclk(pclk), .prst_n(rst_n),
    .mctl(mctl), .mbox(mbox), .mbox_clr(mbox_clr),
    .x_tgl(1'b0), .x_we(1'b0), .x_addr(25'd0), .x_din(8'd0), .x_done(), .x_dout(),
    .keys(32'd0), .pads(28'd0), .joys(10'd0), .osd_on(1'b0),
    .f_dclk(f_dclk), .f_ncs(f_ncs), .f_mosi(f_mosi), .f_miso(f_miso),
    .sd_cke(cke), .sd_cs_n(cs_n), .sd_ras_n(ras_n), .sd_cas_n(cas_n), .sd_we_n(we_n),
    .sd_ba(ba), .sd_a(a), .sd_dqm(dqm), .sd_dq_o(dq_o), .sd_dq_oe(dq_oe), .sd_dq_i(dq_i),
    .vga_r(vr), .vga_g(vg), .vga_b(vb), .vga_hs(vhs), .vga_vs(vvs), .vga_act(vact), .audio(audio)
);

/* the flash: the self-test's image in position 2's ROM area */
flash_model #(.AREA(24'h400000), .TAG(32'hA55A_5AA5), .BASE(24'h401000), .LEN(`IMG_LEN), .REVERSE(0),
              .FILE("test_rom.mem")) u_flash (
    .dclk(f_dclk), .ncs(f_ncs), .mosi(f_mosi), .miso(f_miso)
);

/* pins as seen by the SDRAM (transport delays) */
reg         m_clk = 0, m_cke = 0, m_cs_n = 1, m_ras_n = 1, m_cas_n = 1, m_we_n = 1;
reg  [1:0]  m_ba = 0, m_dqm = DQM_OFF;
reg  [12:0] m_a = 0;
reg  [15:0] m_dq_drv = 'z;
wire [15:0] m_dq;
always @(clk_sd) m_clk <= #(TCO + SD_SHIFT) ~clk_sd;
/* commands and address, delayed */
always @(cke, cs_n, ras_n, cas_n, we_n, ba, a, dqm)
    {m_cke, m_cs_n, m_ras_n, m_cas_n, m_we_n, m_ba, m_a, m_dqm}
       <= #(TCO) {cke, cs_n, ras_n, cas_n, we_n, ba, a, dqm};
/* the data bus, delayed */
always @(dq_oe, dq_o) m_dq_drv <= #(TCO) (dq_oe ? dq_o : 16'hzzzz);
assign m_dq = m_dq_drv;
always @(m_dq) dq_i <= #(TBACK) m_dq;
sdram_model #(.T_CK(T_CK)) u_sdram (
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
        if (ad[0])
        begin
/* the high byte */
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
        sd_peek = ad[0] ? w[15:8] : w[7:0];
    end
endfunction

`ifdef TRACE
/* the first bus answers */
integer n_tr = 0;
always @(posedge clk)
    if (n_tr < `TRACE)
    begin
        if (u_soc.ib_ack && u_soc.ib_cyc && ($realtime > 1526000))
        begin
            $display("%t I %08h -> %08h", $realtime, {u_soc.ib_adr, 2'b00}, u_soc.ib_rdat);
            n_tr = n_tr + 1;
        end
        if (u_soc.db_cyc && u_soc.db_stb && 0)
        begin
            $display("%t Dreq %08h we %b mem %b bus_ack %b wfv %h own %0d e1 %b push %b", $realtime, {u_soc.db_adr, 2'b00}, u_soc.db_we, u_soc.db_mem, u_soc.b_db_ack, u_soc.u_bus.wf_v, u_soc.u_bus.own, u_soc.u_bus.e1, u_soc.u_bus.wf_push);
            n_tr = n_tr + 1;
        end
        if (u_soc.db_ack && u_soc.db_cyc && ($realtime > 1526000))
        begin
            $display("%t D %s %08h sel %h w %08h r %08h", $realtime, u_soc.db_we ? "W" : "R", {u_soc.db_adr, 2'b00}, u_soc.db_sel, u_soc.db_wdat, u_soc.db_rdat);
            n_tr = n_tr + 1;
        end
    end
`endif

`ifdef TRACE
always @(negedge f_ncs) $display("%t flash selected", $realtime);
always @(posedge f_ncs) $display("%t flash deselected, bits %0d addr %h", $realtime, u_flash.nbits, u_flash.addr);
always @(posedge clk) if (u_soc.db_ack && u_soc.db_mem && ($realtime > 202000) && ($realtime < 206000)) $display("%t MEM %s %h sel %h w %h r %h", $realtime, u_soc.db_we ? "W" : "R", {u_soc.db_adr,2'b00}, u_soc.db_sel, u_soc.db_wdat, u_soc.db_rdat);
integer cyc = 0;
always @(posedge clk) cyc = cyc + 1;
always @(posedge clk_sd) if ((u_soc.u_bus.own == 5) && (u_soc.u_bus.m_stb || u_soc.u_bus.m_ack || u_soc.u_bus.m_req)) $display("%t IFILL req %b addr %h stb %b w %h ack %b i %0d", $realtime, u_soc.u_bus.m_req, u_soc.u_bus.m_addr, u_soc.u_bus.m_stb, u_soc.u_bus.m_dout_w, u_soc.u_bus.m_ack, u_soc.u_bus.run_i);
always @(posedge clk_sd) if (0) $display("%t SDW %h wide %b din %h dhi %h", $realtime, u_soc.u_bus.m_addr, u_soc.u_bus.m_wide, u_soc.u_bus.m_din, u_soc.u_bus.m_dhi);
always @(posedge clk) if (0) $display("%t ireq %b iadr %h iack %b idat %h cyc %b rst %b | dreq %b dwe %b dadr %h dack %b | own %0d wfv %h li %b/%h ld %b/%h confi %h e1 %b", $realtime, u_soc.ib_req, {u_soc.ib_adr,2'b00}, u_soc.ib_ack, u_soc.ib_rdat, u_soc.ib_cyc, u_soc.cpu_rst_q, u_soc.db_req, u_soc.db_we, {u_soc.db_adr,2'b00}, u_soc.db_ack, u_soc.u_bus.own, u_soc.u_bus.wf_v, u_soc.u_bus.li_ok, u_soc.u_bus.li_line, u_soc.u_bus.ld_ok, u_soc.u_bus.ld_line, u_soc.u_bus.conf_i, u_soc.u_bus.e1);
always @(posedge clk_sd) if (0) $display("%t cmd %b a %h dqm %b mdq %h | own %0d mreq %b stb %b dq_in %h ack %b state %0d", $realtime, {m_cs_n,m_ras_n,m_cas_n,m_we_n}, m_a, m_dqm, m_dq, u_soc.u_bus.own, u_soc.u_bus.m_req, u_soc.u_bus.m_stb, u_soc.u_bus.u_ram.dq_in, u_soc.u_bus.m_ack, u_soc.u_bus.u_ram.state);
always @(posedge clk) if (u_soc.io_go && u_soc.db_we) $display("%t IO W %h = %h (wf_empty %b)", $realtime, u_soc.io_reg, u_soc.db_wdat, u_soc.wf_empty);
`endif

/* The ESP32's side of the mailbox, as far as the start-up needs it: a file read is answered */
/* "no such file" (the settings file of a first start), a write "done" */
localparam [24:0] MBOX_BASE = 25'h0A60000;
localparam [31:0] R_NOFILE = 32'hFFFF_FFFF;
always @(posedge clk)
    if (mbox && !mbox_clr)
    begin
        #2000;
        $display("\n[tb] mailbox request %0d for %s", sd_peek(MBOX_BASE), {sd_peek(MBOX_BASE + 16), sd_peek(MBOX_BASE + 17),
                 sd_peek(MBOX_BASE + 18), sd_peek(MBOX_BASE + 19), sd_peek(MBOX_BASE + 20), sd_peek(MBOX_BASE + 21),
                 sd_peek(MBOX_BASE + 22), sd_peek(MBOX_BASE + 23), sd_peek(MBOX_BASE + 24)});
        sd_poke(MBOX_BASE + 8, (sd_peek(MBOX_BASE) == 8'd1) ? R_NOFILE[7:0] : 8'd0);
        sd_poke(MBOX_BASE + 9, (sd_peek(MBOX_BASE) == 8'd1) ? R_NOFILE[15:8] : 8'd0);
        sd_poke(MBOX_BASE + 10, (sd_peek(MBOX_BASE) == 8'd1) ? R_NOFILE[23:16] : 8'd0);
        sd_poke(MBOX_BASE + 11, (sd_peek(MBOX_BASE) == 8'd1) ? R_NOFILE[31:24] : 8'd0);
        @(posedge clk);
        mbox_clr = 1'b1;
        @(posedge clk);
        mbox_clr = 1'b0;
    end

/* the CPU's register file starts cleared (the generated core leaves it unknown in simulation; the boot */
/* ROM's first stack writes would carry unknown data to the SDRAM model) */
integer i_rf;
initial
begin
    for (i_rf = 0; i_rf < 32; i_rf = i_rf + 1)
    begin
        u_soc.u_cpu.RegFilePlugin_regFile[i_rf] = 32'd0;
    end
end
/* the debug register: the program's text */
reg [8*64-1:0] last;
always @(posedge clk)
    if (u_soc.io_go && u_soc.db_we && (u_soc.io_reg == W_DEBUG))
    begin
        $write("%c", u_soc.db_wdat[7:0]);
        last = {last[8*63-1:0], u_soc.db_wdat[7:0]};
    end

/* the picture shown, captured line by line from the VGA side */
reg [11:0] pic [0:PIC_W*PIC_H-1];
integer    px_x = 0, px_y = 0, frames_seen = 0;
reg        vs_q = 1'b1, hs_q = 1'b1;
always @(posedge pclk)
begin
    hs_q <= vhs;
    vs_q <= vvs;
    if (vact)
    begin
        if ((px_y >= PIC_TOP) && (px_y < PIC_TOP + PIC_H) && (px_x < PIC_W))
        begin
            pic[(px_y - PIC_TOP) * PIC_W + px_x] = {vr, vg, vb};
        end
        px_x = px_x + 1;
    end
    if (!vhs && hs_q)
    begin
        if (px_x > 0)
        begin
            px_y = px_y + 1;
        end
        px_x = 0;
    end
    if (!vvs && vs_q)
    begin
        px_y = 0;
        frames_seen = frames_seen + 1;
    end
end
task automatic write_ppm;
    integer fd, i;
    begin
        fd = $fopen("frame.ppm", "wb");
        $fwrite(fd, "P6\n%0d %0d\n15\n", PIC_W, PIC_H);
        for (i = 0; i < PIC_W * PIC_H; i = i + 1)
        begin
            $fwrite(fd, "%c%c%c", pic[i][11:8], pic[i][7:4], pic[i][3:0]);
        end
        $fclose(fd);
    end
endtask

/* the run */
integer fd, n, i;
reg [7:0] buffer [0:WAD_MAX-1];
initial
begin
`ifdef DOOM
/* the program at 0, the WAD and its description */
    fd = $fopen("ldoom.bin", "rb");
    n = $fread(buffer, fd, 0, PROG_MAX);
    $fclose(fd);
    for (i = 0; i < n; i = i + 1)
    begin
        sd_poke(i, buffer[i]);
    end
    $display("program: %0d bytes", n);
    fd = $fopen("wad.bin", "rb");
    n = $fread(buffer, fd);
    $fclose(fd);
    for (i = 0; i < n; i = i + 1)
    begin
        sd_poke(WAD_BASE + i, buffer[i]);
    end
    $display("WAD: %0d bytes", n);
    for (i = 0; i < 16; i = i + 1)
    begin
        sd_poke(WADINFO + i, 8'd0);
    end
    {buffer[0], buffer[1], buffer[2], buffer[3]} = 32'h57414449;
    sd_poke(WADINFO + 0, 8'h57);
    sd_poke(WADINFO + 1, 8'h41);
    sd_poke(WADINFO + 2, 8'h44);
    sd_poke(WADINFO + 3, 8'h49);
    sd_poke(WADINFO + 4, n[7:0]);
    sd_poke(WADINFO + 5, n[15:8]);
    sd_poke(WADINFO + 6, n[23:16]);
    sd_poke(WADINFO + 7, n[31:24]);
    sd_poke(WADINFO + 8, "D");
    sd_poke(WADINFO + 9, "O");
    sd_poke(WADINFO + 10, "O");
    sd_poke(WADINFO + 11, "M");
    sd_poke(WADINFO + 12, "1");
    mctl = MCTL_RUN | MCTL_WAD;
`endif
    #(RST_NS);
    rst_n = 1'b1;
    for (i = 0; i < `RUN_MS; i = i + 1)
    begin
        #1000000;
        $display("\n[tb] %0d ms, frames %0d, misses I %0d D %0d", i + 1, frames_seen, 0, 0);
`ifndef DOOM
        if ((last[8*5-1:0] == "PASS\n") || (last[8*7-1:8*2] == "FAIL "))
        begin
            i = `RUN_MS;
        end
`endif
    end
`ifdef DOOM
    write_ppm();
`endif
    $display("[tb] SDRAM model errors: %0d", u_sdram.errors);
`ifdef TRACE
    for (i = 0; i < 16; i = i + 1)
    begin
        $write("%h", {sd_peek(4 * i + 3), sd_peek(4 * i + 2), sd_peek(4 * i + 1), sd_peek(4 * i)});
        $write(" ");
    end
    $display("");
`endif
    $finish;
end

endmodule

`default_nettype wire
