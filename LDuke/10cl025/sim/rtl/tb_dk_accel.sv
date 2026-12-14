/* tb_dk_accel -- LDuke: the drawing unit (dk_accel) through LQuake's lq_bus, md_sdram and the SDRAM model, on */
/* the vectors vec.txt (mk_vec.c, from the C model): B addr byte = a byte into the SDRAM (backdoor, while idle), */
/* C hi lo = a command, S = wait until idle, E addr byte = expected, X = check them. (From LQuake's tb_accel.) */
`timescale 1ns/1ps
module tb_dk_accel;
/* clk_sd 132 MHz, clk 66 MHz; the pins' delays as LQuake's test */
localparam realtime HSD = 3.7879;
localparam real T_CK = 2 * HSD;
localparam real TCO = 4.0;
localparam real TBACK = 0.5;
localparam real SD_SHIFT = 1.339;
/* the watchdog: busy this long without an end */
localparam int STUCK_CLKS = 400000;
reg clk_sd = 1'b0, clk = 1'b0, rst_n = 1'b0;
always #(HSD)
begin
    clk_sd = !clk_sd;
    if (clk_sd)
    begin
        clk = !clk;
    end
end
/* the toggle lq_bus finds the clk edges by */
reg tgl56 = 1'b0;
always @(posedge clk)
begin
    tgl56 <= !tgl56;
end
/* the unit and the bus */
reg         c_we = 0;
reg  [63:0] c_data = 0;
wire        c_full, busy;
wire        a_tgl, a_valid, a_wr, a_wfull, a_wempty;
wire [24:2] a_addr, a_waddr;
wire [31:0] a_rdat, a_wdat;
wire [3:0]  a_wbe;
dk_accel u_acc (.clk(clk), .rst_n(rst_n), .c_we(c_we), .c_data(c_data), .c_full(c_full), .busy(busy),
    .a_tgl(a_tgl), .a_addr(a_addr), .a_valid(a_valid), .a_rdat(a_rdat),
    .a_wr(a_wr), .a_waddr(a_waddr), .a_wdat(a_wdat), .a_wbe(a_wbe), .a_wfull(a_wfull), .a_wempty(a_wempty));
wire        cke, cs_n, ras_n, cas_n, we_n, dq_oe;
wire [1:0]  ba, dqm;
wire [12:0] a;
wire [15:0] dq_o;
reg  [15:0] dq_i = 16'd0;
lq_bus u_bus (.clk_sd(clk_sd), .rst_sd_n(rst_n), .tgl56(tgl56), .cpu_rst(1'b1),
    .ib_stb(1'b0), .ib_adr(30'd0), .ib_ack(), .ib_dat(), .db_stb(1'b0), .db_we(1'b0), .db_adr(30'd0), .db_sel(4'd0),
    .db_wdat(32'd0), .db_ack(), .db_rdat(), .wf_empty(), .v_req(1'b0), .v_addr(25'd0), .v_stb(), .v_data(), .v_done(),
    .x_tgl(1'b0), .x_we(1'b0), .x_addr(25'd0), .x_din(8'd0), .x_done(), .x_dout(),
    .a_tgl(a_tgl), .a_addr(a_addr), .a_valid(a_valid), .a_rdat(a_rdat),
    .a_wr(a_wr), .a_waddr(a_waddr), .a_wdat(a_wdat), .a_wbe(a_wbe), .a_wfull(a_wfull), .a_wempty(a_wempty),
    .sd_cke(cke), .sd_cs_n(cs_n), .sd_ras_n(ras_n), .sd_cas_n(cas_n), .sd_we_n(we_n),
    .sd_ba(ba), .sd_a(a), .sd_dqm(dqm), .sd_dq_o(dq_o), .sd_dq_oe(dq_oe), .sd_dq_i(dq_i));
/* pins as seen by the SDRAM (transport delays) */
reg         m_clk = 0, m_cke = 0, m_cs_n = 1, m_ras_n = 1, m_cas_n = 1, m_we_n = 1;
reg  [1:0]  m_ba = 0, m_dqm = 3;
reg  [12:0] m_a = 0;
reg  [15:0] m_dq_drv = 'z;
wire [15:0] m_dq;
always @(clk_sd) m_clk <= #(TCO + SD_SHIFT) ~clk_sd;
always @(cke, cs_n, ras_n, cas_n, we_n, ba, a, dqm)
    {m_cke, m_cs_n, m_ras_n, m_cas_n, m_we_n, m_ba, m_a, m_dqm} <= #(TCO) {cke, cs_n, ras_n, cas_n, we_n, ba, a, dqm};
always @(dq_oe, dq_o) m_dq_drv <= #(TCO) (dq_oe ? dq_o : 16'hzzzz);
assign m_dq = m_dq_drv;
always @(m_dq) dq_i <= #(TBACK) m_dq;
sdram_model #(.T_CK(T_CK), .T_AC(5.0)) u_sdram (.clk(m_clk), .cke(m_cke), .cs_n(m_cs_n), .ras_n(m_ras_n), .cas_n(m_cas_n),
    .we_n(m_we_n), .ba(m_ba), .a(m_a), .dqm(m_dqm), .dq(m_dq));
/* a byte into / out of the SDRAM model (its address map: bank, row, column) */
task automatic sd_poke(input [24:0] ad, input [7:0] v);
    logic [23:0] key;
    logic [15:0] w;
    key = {ad[11:10], ad[24:12], ad[9:1]};
    w = u_sdram.mem.exists(key) ? u_sdram.mem[key] : 16'h0000;
    if (ad[0])
    begin
        w[15:8] = v;
    end
    else
    begin
        w[7:0] = v;
    end
    u_sdram.mem[key] = w;
endtask
function automatic [7:0] sd_peek(input [24:0] ad);
    logic [15:0] w;
    w = u_sdram.mem.exists({ad[11:10], ad[24:12], ad[9:1]}) ? u_sdram.mem[{ad[11:10], ad[24:12], ad[9:1]}] : 16'h0000;
    return ad[0] ? w[15:8] : w[7:0];
endfunction
/* busy clocks, the unit's states' clocks */
longint busy_clks = 0;
always @(posedge clk)
begin
    if (busy)
    begin
        busy_clks++;
    end
end
initial
begin
    automatic int fd, r, x, y, nc = 0, ne = 0, ok = 0, bad = 0, phase = 0;
    automatic int pe [$];
    automatic byte pv [$];
    string k;
/* the SDRAM model starts up (200 us) */
    #300 rst_n = 1;
    #210000;
    $display("started at %0t", $time); $fflush();
    fd = $fopen("vec.txt", "r");
    while (!$feof(fd))
    begin
        r = $fgets(k, fd);
        if (k.len() < 1)
        begin
            continue;
        end
        if (k[0] == "B")
        begin
/* a byte into the SDRAM */
            r = $sscanf(k, "B %h %h", x, y); sd_poke(x, y);
        end
        else if (k[0] == "C")
        begin
/* a command (a random pause before it now and then) */
            automatic logic [31:0] hi, lo;
            r = $sscanf(k, "C %h %h", hi, lo);
            if ($urandom_range(0, 15) == 0)
            begin
                repeat ($urandom_range(1, 40)) @(posedge clk);
            end
            @(negedge clk);
            while (c_full)
            begin
                @(negedge clk);
            end
            c_data <= {hi, lo}; c_we <= 1; @(posedge clk); #1 c_we <= 0;
            nc++;
        end
        else if (k[0] == "S")
        begin
/* wait until idle */
            automatic int wd = 0;
            repeat (4) @(posedge clk);
            while (busy && (wd < STUCK_CLKS))
            begin
                @(posedge clk); wd++;
            end
            if (wd >= STUCK_CLKS)
            begin
                $display("STUCK at %0t: st %0d hd_v %b cq empty %b f_req %b cw_v %b sw_v %b a_wempty %b", $time, u_acc.st, u_acc.hd_v,
                         u_acc.cq_empty, u_acc.f_req, u_acc.cw_v, u_acc.sw_v, a_wempty);
                $finish;
            end
            repeat (4) @(posedge clk);
        end
        else if (k[0] == "E")
        begin
            r = $sscanf(k, "E %h %h", x, y); pe.push_back(x); pv.push_back(y);
        end
        else if (k[0] == "X")
        begin
/* the check */
            automatic int pb = 0;
            foreach (pe[i])
            begin
                if (sd_peek(pe[i]) == pv[i])
                begin
                    ok++;
                end
                else
                begin
                    bad++; pb++;
                    if (pb <= 5)
                    begin
                        $display("phase %0d: %h expected %h got %h", phase, pe[i], pv[i], sd_peek(pe[i]));
                    end
                end
            end
            ne += pe.size();
            $display("phase %0d: %0d bytes, %0d wrong (at %0t)", phase, pe.size(), pb, $time); $fflush();
            pe.delete(); pv.delete();
            phase++;
        end
    end
    $display("commands %0d, bytes checked %0d: same %0d, different %0d; SDRAM model errors %0d; busy %0d clocks", nc, ne, ok, bad,
             u_sdram.errors, busy_clks);
    $display("%s", ((bad == 0) && (u_sdram.errors == 0) && (ne > 0)) ? "PASS" : "FAIL");
    $finish;
end
endmodule
