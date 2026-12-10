/* tb_zspan -- lq_zspan against Quake II's z spans logged by the simulator (zspan.txt): */
/* Z izi izistep address count = a span (its address from the CPU), Q izi izistep zbase zwidth v u count = a span by */
/* place (the unit computes the address), Y address value = a z value written; the last value per address compared */
`timescale 1ns/1ps
module tb_zspan;
reg clk = 0, rst_n = 0;
always #6.25 clk = !clk;
reg         c_we = 0;
reg  [63:0] c_data = 0;
wire        c_full, busy, w_req;
wire [24:2] w_addr;
wire [31:0] w_data;
wire [3:0]  w_be;
reg         w_ready = 0;
lq_zspan u_z (.clk(clk), .rst_n(rst_n), .c_we(c_we), .c_data(c_data), .c_full(c_full), .busy(busy),
    .w_req(w_req), .w_addr(w_addr), .w_data(w_data), .w_be(w_be), .w_ready(w_ready));
int exp_z [int];
int got [int];
longint busy_clk = 0, nw = 0;
/* the write port takes a word every second clock */
always @(posedge clk) w_ready <= w_req && !w_ready;
always @(posedge clk) if (busy) busy_clk++;
always @(posedge clk)
    if (w_req && w_ready)
    begin
        nw++;
        if (w_be[1:0] == 2'b11) got[{w_addr, 2'd0}] = w_data[15:0];
        if (w_be[3:2] == 2'b11) got[{w_addr, 2'd2}] = w_data[31:16];
    end
task automatic send(input [63:0] d);
    @(negedge clk); while (c_full) @(negedge clk); c_data <= d; c_we <= 1; @(posedge clk); #1 c_we <= 0;
endtask
initial
begin
    automatic int fd, r, a, b, c, n, match = 0, diff = 0, miss = 0, ns = 0, total = 0;
    string k;
    #100 rst_n = 1;
    fd = $fopen("zspan.txt", "r");
    while (!$feof(fd))
    begin
        r = $fgets(k, fd);
        if ((k.len() > 2) && (k[0] == "Z"))
        begin
            r = $sscanf(k, "Z %h %h %h %d", a, b, c, n);
            send({2'b01, 26'd0, 4'd0, b});
            send({2'b01, 26'd0, 4'd1, a});
            send({2'b10, 20'd0, n[9:0], 7'd0, c[24:0]});
            ns++;
        end
        if ((k.len() > 2) && (k[0] == "Q"))
        begin
            automatic int zb, zw, v, u;
            r = $sscanf(k, "Q %h %h %h %d %d %d %d", a, b, zb, zw, v, u, n);
            send({2'b01, 26'd0, 4'd0, b});
            send({2'b01, 26'd0, 4'd2, zb});
            send({2'b01, 26'd0, 4'd3, zw});
            send({2'b11, 2'b11, 1'b0, n[9:0], v[7:0], u[8:0], a});
            ns++;
        end
        if ((k.len() > 2) && (k[0] == "Y")) begin r = $sscanf(k, "Y %h %h", a, b); exp_z[a] = b; total++; end
    end
    $fclose(fd);
    @(posedge clk); @(posedge clk); while (busy) @(posedge clk);
    foreach (exp_z[x]) if (!got.exists(x)) miss++; else if (got[x] == exp_z[x]) match++; else begin diff++; $display("diff at %h: expected %h got %h", x, exp_z[x], got[x]); end
    $display("spans %0d, z values %0d (addresses %0d): same %0d, different %0d, not written %0d", ns, total, exp_z.num(), match, diff, miss);
    $display("busy clocks %0d: %.3f z per clock, words written %0d", busy_clk, real'(total) / busy_clk, nw);
    $finish;
end
endmodule
