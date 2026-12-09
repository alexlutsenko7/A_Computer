/* tb_poly -- lq_poly against Quake II's model spans logged by the simulator (poly.txt): */
/* P idx value = a parameter, L addr word = a package word, Z addr z = a z read, T addr byte = a texel read, */
/* C addr byte = a colormap read, W addr byte = a pixel written, Y addr z = a z written, G clocks ir = the command */
/* (the model's clocks). Per command: its packages, z values and texels are the memory (the z cache is flushed */
/* when a z value changed from outside since the last command), its pixels and z values are compared. */
`timescale 1ns/1ps
module tb_poly;
reg clk = 0, rst_n = 0;
always #6.25 clk = !clk;
reg         c_we = 0;
reg  [63:0] c_data = 0;
wire        c_full, busy, f_req, w_req;
wire [24:5] f_line;
reg         f_valid = 0;
reg  [31:0] f_data = 0;
wire [24:2] w_addr;
wire [31:0] w_data;
wire [3:0]  w_be;
reg         w_ready = 0;
wire [24:0] k_ra, z_ra;
wire [31:0] k_q, z_q, z_wd;
wire        k_hit, k_we, k_twe, k_busy, z_hit, z_we, z_twe, z_busy;
wire [24:2] k_waddr, z_waddr;
wire [3:0]  z_be;
wire [13:2] m_ra;
reg  [31:0] m_q;
reg         z_flush = 0;
lq_poly u_poly (.clk(clk), .rst_n(rst_n), .c_we(c_we), .c_data(c_data), .c_full(c_full), .busy(busy),
    .f_req(f_req), .f_line(f_line), .f_valid(f_valid), .f_data(f_data),
    .k_ra(k_ra), .k_q(k_q), .k_hit(k_hit), .k_we(k_we), .k_waddr(k_waddr), .k_twe(k_twe), .k_busy(k_busy),
    .z_ra(z_ra), .z_q(z_q), .z_hit(z_hit), .z_we(z_we), .z_waddr(z_waddr), .z_be(z_be), .z_wd(z_wd), .z_twe(z_twe), .z_busy(z_busy),
    .m_ra(m_ra), .m_q(m_q),
    .w_req(w_req), .w_addr(w_addr), .w_data(w_data), .w_be(w_be), .w_ready(w_ready));
lq_cache #(.LINE_BITS(8)) u_skin (.clk(clk), .rst_n(rst_n), .flush(1'b0), .busy(k_busy), .ra(k_ra), .q(k_q), .hit(k_hit),
    .w_we(k_we), .w_addr(k_waddr), .w_be(4'b1111), .w_d(f_data), .t_we(k_twe), .t_line(k_waddr[24:5]));
lq_cache #(.LINE_BITS(7)) u_zc (.clk(clk), .rst_n(rst_n), .flush(z_flush), .busy(z_busy), .ra(z_ra), .q(z_q), .hit(z_hit),
    .w_we(z_we), .w_addr(z_waddr), .w_be(z_be), .w_d(z_wd), .t_we(z_twe), .t_line(z_waddr[24:5]));
reg [31:0] cmram [0:4095];
always @(posedge clk) m_q <= cmram[m_ra];
byte mem [int];
byte exp_px [int];
byte got [int];
string lines [$];
integer fills = 0, nw = 0, zflushes = 0;
longint busy_clk = 0, model_clk = 0;
always @(posedge clk) if (busy) busy_clk++;
function automatic byte mb(int a);
    return mem.exists(a) ? mem[a] : 8'd0;
endfunction
/* line fills: 8 words after 10 clocks */
always @(posedge clk)
    if (f_req)
    begin
        automatic int line = {f_line, 5'd0};
        repeat (10) @(posedge clk);
        for (int w = 0; w < 8; w++)
        begin
            f_valid <= 1;
            f_data  <= {mb(line+4*w+3), mb(line+4*w+2), mb(line+4*w+1), mb(line+4*w)};
            @(posedge clk);
        end
        f_valid <= 0;
        fills++;
    end
/* the write port takes a word every second clock; the words go into the memory */
always @(posedge clk) w_ready <= w_req && !w_ready;
always @(posedge clk)
    if (w_req && w_ready)
    begin
        nw++;
        for (int k = 0; k < 4; k++) if (w_be[k]) begin got[{w_addr, 2'd0} + k] = w_data[8*k +: 8]; mem[{w_addr, 2'd0} + k] = w_data[8*k +: 8]; end
    end
task automatic send(input [63:0] d);
    @(negedge clk); while (c_full) @(negedge clk); c_data <= d; c_we <= 1; @(posedge clk); #1 c_we <= 0;
endtask
initial
begin
    automatic int fd, r, a, b, start = 0, match = 0, diff = 0, miss = 0, total = 0, ncmd = 0, cmap = 0;
    automatic bit seen [int];
    automatic bit changed;
    string k;
    fd = $fopen("poly.txt", "r");
    while (!$feof(fd)) begin r = $fgets(k, fd); if (k.len() > 2) lines.push_back(k); end
    $fclose(fd);
/* the colormap and the skins: the same for all commands */
    foreach (lines[i])
    begin
        if (lines[i].substr(0, 4) == "P 13 ") r = $sscanf(lines[i], "P 13 %h", cmap);
        if (lines[i][0] == "C") begin r = $sscanf(lines[i], "C %h %h", a, b); cmram[(a - cmap) >> 2][8*((a - cmap) & 3) +: 8] = b; end
        if (lines[i][0] == "T") begin r = $sscanf(lines[i], "T %h %h", a, b); mem[a] = b; end
    end
    #100 rst_n = 1;
    foreach (lines[i])
    begin
        if (lines[i][0] == "G")
        begin
            exp_px.delete(); got.delete(); seen.delete(); changed = 0;
            for (int j = start; j < i; j++)
            begin
                if (lines[j][0] == "L") begin r = $sscanf(lines[j], "L %h %h", a, b); for (int q = 0; q < 4; q++) mem[a + q] = b[8*q +: 8]; end
                if (lines[j][0] == "Z")
                begin
                    r = $sscanf(lines[j], "Z %h %h", a, b);
/* the first read of each z: the memory before the command */
                    if (!seen.exists(a))
                    begin
                        seen[a] = 1;
                        if ((mb(a) != b[7:0]) || (mb(a + 1) != b[15:8])) changed = 1;
                        mem[a] = b[7:0]; mem[a + 1] = b[15:8];
                    end
                end
                if (lines[j][0] == "W") begin r = $sscanf(lines[j], "W %h %h", a, b); exp_px[a] = b; end
                if (lines[j][0] == "Y") begin r = $sscanf(lines[j], "Y %h %h", a, b); exp_px[a] = b[7:0]; exp_px[a + 1] = b[15:8]; end
            end
            if (changed)
            begin
                @(negedge clk); z_flush <= 1; @(negedge clk); z_flush <= 0; zflushes++;
            end
            for (int j = start; j < i; j++)
                if ((lines[j][0] == "P") && (lines[j].substr(0, 4) != "P 13 ") && (lines[j].substr(0, 4) != "P 14 "))
                begin
                    r = $sscanf(lines[j], "P %d %h", a, b); send({2'b01, 26'd0, a[3:0], b[31:0]});
                end
            send({2'b11, 62'd0});
            @(posedge clk); @(posedge clk); while (busy) @(posedge clk);
            foreach (exp_px[x]) if (!got.exists(x)) miss++; else if (got[x] == exp_px[x]) match++; else diff++;
            r = $sscanf(lines[i], "G %d", a); model_clk += a;
            ncmd++;
            start = i + 1;
        end
    end
    total = match + diff + miss;
    $display("commands %0d, bytes written (pixels + z) %0d: same %0d (%.2f %%), different %0d, not written %0d", ncmd, total, match, 100.0 * match / total, diff, miss);
    $display("busy clocks %0d (model %0d); line fills %0d, words written %0d, z cache flushes %0d", busy_clk, model_clk, fills, nw, zflushes);
    $finish;
end
endmodule
