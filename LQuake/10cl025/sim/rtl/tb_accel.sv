/* tb_accel -- lq_accel (all four drawing units, the shared caches and colormap) through lq_bus, md_sdram and */
/* the SDRAM model, on the mixed command stream mix.txt (mkmix.py): B addr byte = a byte into the SDRAM */
/* (backdoor, while idle), C unit hi lo = a command, S = wait until idle, E addr byte = expected, X = check. */
`timescale 1ns/1ps
module tb_accel;
localparam realtime HSD = 3.7879;
localparam real T_CK = 2 * HSD;
localparam real TCO = 4.0;
localparam real TBACK = 0.5;
localparam real SD_SHIFT = 1.339;
reg clk_sd = 1'b0, clk = 1'b0, rst_n = 1'b0;
always #(HSD)
begin
    clk_sd = !clk_sd;
    if (clk_sd)
    begin
        clk = !clk;
    end
end
reg tgl56 = 1'b0;
always @(posedge clk) tgl56 <= !tgl56;
/* the units and the bus */
reg         c_we = 0;
reg  [63:0] c_data = 0;
wire        c_full, busy;
wire        a_tgl, a_valid, a_wr, a_wfull, a_wempty;
wire [24:2] a_addr, a_waddr;
wire [31:0] a_rdat, a_wdat;
wire [3:0]  a_wbe;
lq_accel u_acc (.clk(clk), .rst_n(rst_n), .c_we(c_we), .c_data(c_data), .c_full(c_full), .busy(busy),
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
task automatic sd_poke(input [24:0] ad, input [7:0] v);
    logic [23:0] key;
    logic [15:0] w;
    key = {ad[11:10], ad[24:12], ad[9:1]};
    w = u_sdram.mem.exists(key) ? u_sdram.mem[key] : 16'h0000;
    if (ad[0]) w[15:8] = v; else w[7:0] = v;
    u_sdram.mem[key] = w;
endtask
function automatic [7:0] sd_peek(input [24:0] ad);
    logic [15:0] w;
    w = u_sdram.mem.exists({ad[11:10], ad[24:12], ad[9:1]}) ? u_sdram.mem[{ad[11:10], ad[24:12], ad[9:1]}] : 16'h0000;
    return ad[0] ? w[15:8] : w[7:0];
endfunction
/* a watchdog: busy for 200,000 clocks */
int bcount = 0;
always @(posedge clk)
begin
    bcount = busy ? bcount + 1 : 0;
    if (bcount == 200000)
    begin
        $display("STUCK at %0t: cur %0d unit busy %b%b%b%b own %0d hd_v %b cq empty %b a_wempty %b bus own %0d af_n %0d", $time, u_acc.cur,
                 u_acc.u_busy[3], u_acc.u_busy[2], u_acc.u_busy[1], u_acc.u_busy[0], u_acc.own, u_acc.hd_v, u_acc.cq_empty, a_wempty, u_bus.own, u_bus.af_n);
        $display("  poly cs %0d f_busy %b f_dest %0d ms %0d pb_full %b pf_run %b pf_end %b v %b%b%b pw %b po %b zw %b zo %b w_req %b stall_w %b miss2 %b k_hit %b z_hit %b c8busy %b c4busy %b",
                 u_acc.u_poly.cs, u_acc.u_poly.f_busy, u_acc.u_poly.f_dest, u_acc.u_poly.ms_st, u_acc.u_poly.pb_full, u_acc.u_poly.pf_run, u_acc.u_poly.pf_end,
                 u_acc.u_poly.v1, u_acc.u_poly.v2, u_acc.u_poly.v3, u_acc.u_poly.pw_v, u_acc.u_poly.po_v, u_acc.u_poly.zw_v, u_acc.u_poly.zo_v, u_acc.u_poly.w_req,
                 u_acc.u_poly.stall_w, u_acc.u_poly.miss2, u_acc.c8_hit, u_acc.c4_hit, u_acc.c8_busy, u_acc.c4_busy);
        $display("  own8 %0d own4 %0d pf_p %b sf_p %b bf_p %b; poly pn %0d", u_acc.own8, u_acc.own4, u_acc.pf_p, u_acc.sf_p, u_acc.bf_p, u_acc.u_poly.pn);
        $finish;
    end
end
/* busy time per unit */
longint ub [0:3];
always @(posedge clk) if (busy) ub[u_acc.cur]++;
initial
begin
    automatic int fd, r, x, y, u, nc = 0, ne = 0, ok = 0, bad = 0, phase = 0, nl = 0;
    automatic int pe [$];
    automatic byte pv [$];
    string k;
    longint t0;
    for (int i = 0; i < 4; i++) ub[i] = 0;
/* the SDRAM model starts up (200 us) */
    #300 rst_n = 1;
    #210000;
    $display("started at %0t", $time); $fflush();
    fd = $fopen("mix.txt", "r");
    while (!$feof(fd))
    begin
        r = $fgets(k, fd);
        nl++;
        if ((nl % 5000) == 0) begin $display("line %0d at %0t", nl, $time); $fflush(); end
        if (k.len() < 1) continue;
        if (k[0] == "B")
        begin
            r = $sscanf(k, "B %h %h", x, y); sd_poke(x, y);
        end
        else if (k[0] == "C")
        begin
            automatic logic [31:0] hi, lo;
            r = $sscanf(k, "C %d %h %h", u, hi, lo);
            @(negedge clk); while (c_full) @(negedge clk);
            c_data <= {hi, lo}; c_we <= 1; @(posedge clk); #1 c_we <= 0;
            nc++;
        end
        else if (k[0] == "S")
        begin
            automatic int wd = 0;
            repeat (4) @(posedge clk);
            while (busy && (wd < 400000)) begin @(posedge clk); wd++; end
            if (wd >= 400000)
            begin
                $display("STUCK at %0t: cur %0d unit busy %b%b%b%b own %0d hd_v %b cq empty %b a_wempty %b own_bus %0d af_n %0d", $time, u_acc.cur,
                         u_acc.u_busy[3], u_acc.u_busy[2], u_acc.u_busy[1], u_acc.u_busy[0], u_acc.own, u_acc.hd_v, u_acc.cq_empty, a_wempty, u_bus.own, u_bus.af_n);
                $display("  blocks cs %0d ms %0d rd_run %b lq %0d/%0d; span cs %0d ms %0d; poly cs %0d f_busy %b ms %0d", u_acc.u_blocks.cs, u_acc.u_blocks.ms_st,
                         u_acc.u_blocks.rd_run, u_acc.u_blocks.lq_wp, u_acc.u_blocks.lq_rp, u_acc.u_span.cs, u_acc.u_span.ms_st, u_acc.u_poly.cs, u_acc.u_poly.f_busy, u_acc.u_poly.ms_st);
                $finish;
            end
            repeat (4) @(posedge clk);
        end
        else if (k[0] == "W")
        begin
            repeat (4) @(posedge clk);
            while (busy) @(posedge clk);
        end
        else if (k[0] == "E")
        begin
            r = $sscanf(k, "E %h %h", x, y); pe.push_back(x); pv.push_back(y);
        end
        else if (k[0] == "X")
        begin
            automatic int pb = 0;
            foreach (pe[i]) if (sd_peek(pe[i]) == pv[i]) ok++; else begin bad++; pb++; if (pb <= 3) $display("phase %0d: %h expected %h got %h", phase, pe[i], pv[i], sd_peek(pe[i])); end
            ne += pe.size();
            $display("phase %0d: %0d bytes, %0d wrong (at %0t)", phase, pe.size(), pb, $time); $fflush();
            pe.delete(); pv.delete();
            phase++;
        end
    end
    $display("commands %0d, bytes checked %0d: same %0d, different %0d; SDRAM model errors %0d", nc, ne, ok, bad, u_sdram.errors);
    $display("busy clocks: span %0d, blocks %0d, poly %0d, zspan %0d", ub[0], ub[1], ub[2], ub[3]);
    $finish;
end
endmodule
