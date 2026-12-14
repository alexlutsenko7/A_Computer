/* tb_lduke -- LDuke: the computer (dk_soc) with the SDRAM and flash models (Questa; from LQuake's tb_lquake) */
/* */
/* The boot ROM copies the self-test (sw/test, test_rom.mem) from the flash model (LDuke's tag in position */
/* 2's ROM area) and starts it; the test checks the memory, the registers and the drawing units through */
/* their registers and prints PASS / FAIL through the debug register, which this bench shows. */
/* +define+RUN_MS=n: the longest run. */
`timescale 1ns/1ps
`default_nettype none

module tb_lduke;

/* half periods: clk_sd 132 MHz (clk = half of it, same edges), pclk 25.208 MHz */
localparam realtime HSD = 3.7879;
localparam realtime HPX = 19.835;
localparam real T_CK = 2 * HSD;
/* pin delays (as the other machines' benches) */
localparam real TCO = 4.0;
localparam real TBACK = 0.5;
localparam real SD_SHIFT = 1.339;
/* the SDRAM's access time at CAS latency 3 (W9825G6KH-6: 5 ns) */
localparam real T_AC = 5.0;
/* reset time; the DQM pins off */
localparam integer RST_NS = 300;
/* the stack's top, the area below it filled */
localparam [24:0] STACK_TOP = 25'h0A40000;
localparam integer STACK_BYTES = 65536;
localparam integer DQM_OFF = 3;
/* the debug register's word, the ESP32 control word (run, WAD) */
localparam [3:0]  W_DEBUG = 4'hE;
localparam [31:0] MCTL_RUN = 32'h8000_0000;
localparam [31:0] MCTL_WAD = 32'h4000_0000;

/* the picture: 640 x 480, the first line of the 400 picture lines */
localparam integer PIC_W = 640;
localparam integer PIC_H = 400;
localparam integer PIC_TOP = 40;
`ifndef RUN_MS
`define RUN_MS 3
`endif
localparam [31:0] RESET_VECTOR = 32'h1000_0000;
localparam [18:0] TICK_CLKS = 19'd3999;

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
dk_soc #(.BOOT_HEX("dk_boot.hex"), .RESET_VECTOR(RESET_VECTOR), .TICK_CLKS(TICK_CLKS)) u_soc (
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
flash_model #(.AREA(24'h400000), .TAG(32'hA55A_C33C), .BASE(24'h401000), .LEN(`IMG_LEN), .REVERSE(0),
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

`ifdef FETCH
integer n_f = 0, n_c = 0, n_x = 0;
always #50000 $display("%t PC %08h flash ncs %b", $realtime, {u_soc.ib_adr, 2'b00}, f_ncs);
integer n_b = 0, n_i = 0, n_d = 0;
reg d_prev = 0;
always @(posedge clk)
    if ((n_d < 80) && ($realtime > 201500) && ($realtime < 260000) && (u_soc.db_cyc || d_prev))
    begin
        $display("%t D cyc %b stb %b we %b adr %08h sel %b ack %b mem %b io %b | wf_v %h wfull %b rq_d %b r1_d %b own %0d", $realtime, u_soc.db_cyc, u_soc.db_stb, u_soc.db_we,
                 {u_soc.db_adr, 2'b00}, u_soc.db_sel, u_soc.db_ack, u_soc.db_mem, u_soc.db_io, u_soc.u_bus.wf_v, u_soc.u_bus.wf_full, u_soc.u_bus.rq_d, u_soc.u_bus.r1_d, u_soc.u_bus.own);
        n_d = n_d + 1;
    end
always @(posedge clk) d_prev <= u_soc.db_cyc;
integer n_a = 0;
always @(posedge clk)
    if ((n_a < 300) && ($realtime > 203000) && ((u_soc.ib_ack && u_soc.ib_cyc) || (u_soc.db_ack && u_soc.db_cyc)))
    begin
        if (u_soc.ib_ack && u_soc.ib_cyc) $display("%t IA %08h %08h", $realtime, {u_soc.ib_adr, 2'b00}, u_soc.ib_rdat);
        if (u_soc.db_ack && u_soc.db_cyc) $display("%t DA %s %08h w %08h r %08h", $realtime, u_soc.db_we ? "W" : "R", {u_soc.db_adr, 2'b00}, u_soc.db_wdat, u_soc.db_rdat);
        n_a = n_a + 1;
    end
always @(posedge clk)
    if ((n_i < 30) && ($realtime > 249000))
    begin
        $display("%t icyc %b istb %b iadr %08h iack %b rom_i %b rom_ai %b rom_ad %b | dcyc %b dstb %b dadr %08h dwe %b dack %b io_go %b", $realtime, u_soc.ib_cyc, u_soc.ib_stb,
                 {u_soc.ib_adr, 2'b00}, u_soc.ib_ack, u_soc.rom_i, u_soc.rom_ai, u_soc.rom_ad, u_soc.db_cyc, u_soc.db_stb, {u_soc.db_adr, 2'b00}, u_soc.db_we, u_soc.db_ack, u_soc.io_go);
        n_i = n_i + 1;
    end
always @(posedge clk_sd)
    if ((n_b < 60) && ($realtime > 212000) && (u_soc.db_cyc || (u_soc.u_bus.own != 0)))
    begin
        $display("%t own %0d r1_d %b rq_d %b conf %h wfv %h ld_ok %b ld_line %h dadr %h dstb %b dwe %b mreq %b mack %b stb %b state %0d", $realtime, u_soc.u_bus.own,
                 u_soc.u_bus.r1_d, u_soc.u_bus.rq_d, u_soc.u_bus.conf_d, u_soc.u_bus.wf_v, u_soc.u_bus.ld_ok, u_soc.u_bus.ld_line, {u_soc.db_adr, 2'b00},
                 u_soc.db_stb, u_soc.db_we, u_soc.u_bus.m_req, u_soc.u_bus.m_ack, u_soc.u_bus.m_stb, u_soc.u_bus.u_ram.state);
        n_b = n_b + 1;
    end
always @(posedge clk)
    if ((n_x < 10) && u_soc.db_cyc && u_soc.db_stb && u_soc.db_we && ((^u_soc.db_wdat) === 1'bx))
    begin
        $display("%t X WRITE %08h sel %b data %08h", $realtime, {u_soc.db_adr, 2'b00}, u_soc.db_sel, u_soc.db_wdat);
        n_x = n_x + 1;
    end
always @(posedge clk_sd)
    if ((n_x < 20) && u_soc.u_bus.m_req && u_soc.u_bus.m_we && (((^u_soc.u_bus.m_din) === 1'bx) || ((^u_soc.u_bus.m_dhi) === 1'bx)))
    begin
        $display("%t X SDRAM WRITE own %0d addr %h din %h dhi %h wide %b", $realtime, u_soc.u_bus.own, u_soc.u_bus.m_addr, u_soc.u_bus.m_din, u_soc.u_bus.m_dhi, u_soc.u_bus.m_wide);
        n_x = n_x + 1;
    end
always @(posedge clk)
    if ((n_c < 12) && ($realtime > 300))
    begin
        $display("%t rst %b cyc %b stb %b adr %08h ack %b rom_i %b rom_ai %b q %08h | dcyc %b dadr %08h", $realtime, u_soc.cpu_rst_q, u_soc.ib_cyc, u_soc.ib_stb,
                 {u_soc.ib_adr, 2'b00}, u_soc.ib_ack, u_soc.rom_i, u_soc.rom_ai, u_soc.rom_q, u_soc.db_cyc, {u_soc.db_adr, 2'b00});
        n_c = n_c + 1;
    end
always @(posedge clk)
    if ((n_f < 40) && u_soc.ib_ack && u_soc.ib_cyc)
    begin
        $display("%t I %08h -> %08h", $realtime, {u_soc.ib_adr, 2'b00}, u_soc.ib_rdat);
        n_f = n_f + 1;
    end
`endif
/* the CPU's register files start cleared (the generated core leaves them unknown in simulation) */
integer i_rf;
initial
begin
    for (i_rf = 0; i_rf < 32; i_rf = i_rf + 1)
    begin
        u_soc.u_cpu.RegFilePlugin_regFile[i_rf] = 32'd0;
        u_soc.u_cpu.FpuPlugin_fpu.rf_ram[i_rf] = 34'd0;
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
integer fd, n, i, j_st;
initial
begin
/* the stack's area holds zeros (real memory holds some value; the model's unwritten words are unknown) */
    for (j_st = 0; j_st < STACK_BYTES; j_st = j_st + 2)
    begin
        sd_poke(STACK_TOP - STACK_BYTES + j_st, 8'd0);
        sd_poke(STACK_TOP - STACK_BYTES + j_st + 1, 8'd0);
    end
    #(RST_NS);
    rst_n = 1'b1;
    for (i = 0; i < `RUN_MS; i = i + 1)
    begin
        #1000000;
        $display("\n[tb] %0d ms, frames %0d, misses I %0d D %0d", i + 1, frames_seen, 0, 0);
/* the drawing unit's state */
        $display("[tb] unit: state %0d, busy %b, FIFO %0d / %0d, head %b, fill %b, collector %b%b, a_wempty %b, caches busy %b%b",
                 u_soc.u_accel.st, u_soc.u_accel.busy, u_soc.u_accel.cq_wp, u_soc.u_accel.cq_rp, u_soc.u_accel.hd_v,
                 u_soc.u_accel.f_req, u_soc.u_accel.cw_v, u_soc.u_accel.sw_v, u_soc.u_accel.a_wempty, u_soc.u_accel.tc_busy,
                 u_soc.u_accel.pc_busy);
        $display("[tb] CPU: instruction bus %h, data bus %h (we %b)", {u_soc.ib_adr, 2'b00}, {u_soc.db_adr, 2'b00}, u_soc.db_we);
        if ((last[8*5-1:0] == "PASS\n") || (last[8*8-1:8*3] == "FAIL "))
        begin
            i = `RUN_MS;
        end
    end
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
