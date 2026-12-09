/* tb_span -- lq_span against real Quake II spans logged by the simulator (spans.txt), surface by surface: */
/* a surface's texels (M lines) are its memory, its commands (P, S) go in, its pixels (W) are compared */
`timescale 1ns/1ps
module tb_span;
reg clk = 0, rst_n = 0;
always #6.25 clk = !clk;
reg         c_we = 0;
reg  [63:0] c_data = 0;
wire        c_full, busy, f_req, p_req;
wire [24:5] f_line;
reg         f_valid = 0;
reg  [31:0] f_data = 0;
wire [24:0] p_addr;
wire [7:0]  p_data;
wire [24:0] k_ra;
wire [31:0] k_q;
wire        k_hit, k_we, k_twe, k_flush, k_busy;
wire [24:2] k_waddr;
lq_span u_span (.clk(clk), .rst_n(rst_n), .c_we(c_we), .c_data(c_data), .c_full(c_full), .busy(busy),
    .f_req(f_req), .f_line(f_line), .f_valid(f_valid), .f_data(f_data),
    .k_ra(k_ra), .k_q(k_q), .k_hit(k_hit), .k_we(k_we), .k_waddr(k_waddr), .k_twe(k_twe), .k_flush(k_flush), .k_busy(k_busy),
    .p_req(p_req), .p_addr(p_addr), .p_data(p_data), .p_ready(1'b1));
lq_cache #(.LINE_BITS(8)) u_cache (.clk(clk), .rst_n(rst_n), .flush(k_flush), .busy(k_busy), .ra(k_ra), .q(k_q), .hit(k_hit),
    .w_we(k_we), .w_addr(k_waddr), .w_be(4'b1111), .w_d(f_data), .t_we(k_twe), .t_line(k_waddr[24:5]));
byte mem [int];
byte exp_px [int];
byte got [int];
string lines [$];
integer fills = 0, nshow = 0;
longint busy_clk = 0;
longint fill_clk = 0, qe_clk = 0;
always @(posedge clk) if (busy) begin busy_clk++; if (u_span.ms_st != 0) fill_clk++; else if (u_span.q_empty && !u_span.pact && (u_span.cs != 0)) qe_clk++; end
always @(posedge clk)
    if (f_req)
    begin
        automatic int line = {f_line, 5'd0};
        repeat (10) @(posedge clk);
        for (int w = 0; w < 8; w++)
        begin
            f_valid <= 1;
            f_data  <= {mem.exists(line+4*w+3) ? mem[line+4*w+3] : 8'd0, mem.exists(line+4*w+2) ? mem[line+4*w+2] : 8'd0,
                        mem.exists(line+4*w+1) ? mem[line+4*w+1] : 8'd0, mem.exists(line+4*w) ? mem[line+4*w] : 8'd0};
            @(posedge clk);
        end
        f_valid <= 0;
        fills++;
    end
always @(posedge clk) if (p_req) got[p_addr] = p_data;
integer npush = 0, nreq = 0, npx = 0, nspan = 0, nwr = 0;
always @(posedge clk) begin if ((u_span.cs == 4'd0) && (u_span.cq_wp != u_span.cq_rp) && (u_span.cq_head[63:62] == 2'b10)) nspan++; if (c_we && !c_full && (c_data[63:62] == 2'b10)) nwr++; end
always @(posedge clk) begin if (p_req) nreq++; if ((u_span.cs == 4'd10) && !u_span.q_full) npx += u_span.scount; end
always @(posedge clk) if ((u_span.cs == 4'd10) && !u_span.q_full && (npush < 12)) begin $display("push pd=%h n=%0d left=%0d", u_span.pdest, u_span.scount, u_span.left); npush++; end
task automatic run_block(int first, int last, inout int match, inout int diff, inout int miss);
    int a, b, u, v, c, r;
    exp_px.delete(); got.delete();
    for (int i = first; i < last; i++)
    begin
        if (lines[i][0] == "M") begin r = $sscanf(lines[i], "M %h %h", a, b); mem[a] = b; end
        if (lines[i][0] == "W") begin r = $sscanf(lines[i], "W %h %h", a, b); exp_px[a] = b; end
    end
    for (int i = first; i < last; i++)
    begin
        if ((lines[i][0] == "P") || (lines[i][0] == "S"))
        begin
            if (lines[i][0] == "P") begin r = $sscanf(lines[i], "P %d %h", a, b); c_data <= {2'b01, 25'd0, a[4:0], b[31:0]}; end
            else begin r = $sscanf(lines[i], "S %d %d %d", u, v, c); c_data <= {2'b10, 32'd0, c[9:0], v[9:0], u[9:0]}; end
            @(negedge clk); while (c_full) @(negedge clk); c_we <= 1; @(posedge clk); #1 c_we <= 0;
        end
    end
    @(posedge clk); @(posedge clk); while (busy) @(posedge clk);
    begin
        automatic int m0 = miss;
        foreach (exp_px[k]) if (!got.exists(k)) miss++; else if (got[k] == exp_px[k]) match++; else diff++;
        if ((miss > m0) && (nshow < 3))
        begin
            nshow++;
            $display("block %0d..%0d: expected %0d written %0d; p_req %0d, pushed %0d, spans written %0d, taken %0d", first, last, exp_px.num(), got.num(), nreq, npx, nwr, nspan);
            for (int i = first; i < last; i++) if (lines[i][0] == "S") $write("%s", lines[i]);
            foreach (exp_px[k]) if (!got.exists(k)) begin $display("first missing %h", k); break; end
        end
    end
endtask
initial
begin
    automatic int fd, r, start = 0, match = 0, diff = 0, miss = 0, total = 0;
    string k;
    fd = $fopen("spans.txt", "r");
    while (!$feof(fd)) begin r = $fgets(k, fd); if (k.len() > 2) lines.push_back(k); end
    $fclose(fd);
    #100 rst_n = 1;
    for (int i = 1; i <= lines.size(); i++)
        if ((i == lines.size()) || (lines[i].substr(0, 3) == "P 3 "))
        begin
            run_block(start, i, match, diff, miss);
            start = i;
        end
    total = match + diff + miss;
    $display("pixels %0d: same %0d (%.2f %%), different %0d, not written %0d", total, match, 100.0 * match / total, diff, miss);
    $display("busy clocks %0d: %.3f pixels per clock; line fills %0d; clocks filling %0d, pixel engine waiting for the calculator %0d", busy_clk, real'(total) / busy_clk, fills, fill_clk, qe_clk);
    $finish;
end
endmodule
