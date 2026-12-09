/* tb_blocks -- lq_blocks against real Quake II surface blocks logged by the simulator (blocks.txt): */
/* P idx value = a parameter, L addr word = a lightmap word, M addr byte = a texel / colormap byte read, */
/* W addr byte = a pixel written, G clocks = the command (the model's clocks). Per command: its lightmap words, */
/* its parameters and go; its pixels are compared. Texels and colormap are one memory for all commands. */
`timescale 1ns/1ps
module tb_blocks;
reg clk = 0, rst_n = 0;
always #6.25 clk = !clk;
reg         c_we = 0;
reg  [63:0] c_data = 0;
wire        c_full, busy, l_req, f_req, w_req;
wire [24:2] l_addr, w_addr;
wire [24:5] f_line;
reg         l_valid = 0, f_valid = 0;
reg  [31:0] l_data = 0, f_data = 0;
wire [31:0] w_data;
wire [3:0]  w_be;
wire [24:0] k_ra;
wire [31:0] k_q;
wire        k_hit, k_we, k_twe, k_flush, k_busy, m_we;
wire [24:2] k_waddr;
wire [13:2] m_ra, m_waddr;
reg  [31:0] m_q;
lq_blocks u_blk (.clk(clk), .rst_n(rst_n), .c_we(c_we), .c_data(c_data), .c_full(c_full), .busy(busy),
    .l_req(l_req), .l_addr(l_addr), .l_valid(l_valid), .l_data(l_data),
    .f_req(f_req), .f_line(f_line), .f_valid(f_valid), .f_data(f_data),
    .k_ra(k_ra), .k_q(k_q), .k_hit(k_hit), .k_we(k_we), .k_waddr(k_waddr), .k_twe(k_twe), .k_flush(k_flush), .k_busy(k_busy),
    .m_ra(m_ra), .m_q(m_q), .m_we(m_we), .m_waddr(m_waddr),
    .w_req(w_req), .w_addr(w_addr), .w_data(w_data), .w_be(w_be), .w_ready(1'b1));
lq_cache #(.LINE_BITS(7)) u_cache (.clk(clk), .rst_n(rst_n), .flush(k_flush), .busy(k_busy), .ra(k_ra), .q(k_q), .hit(k_hit),
    .w_we(k_we), .w_addr(k_waddr), .w_be(4'b1111), .w_d(f_data), .t_we(k_twe), .t_line(k_waddr[24:5]));
reg [31:0] cmram [0:4095];
always @(posedge clk) begin if (m_we) cmram[m_waddr] <= f_data; m_q <= cmram[m_ra]; end
byte mem [int];
localparam int CM_SIZE = 16384;
localparam [31:0] CM_NEW = 32'h01F0_0000;
int cmap;
int  lmem [int];
byte exp_px [int];
byte got [int];
string lines [$];
integer fills = 0, lreads = 0, writes = 0;
longint busy_clk = 0, fill_clk = 0, model_clk = 0;
always @(posedge clk) if (busy) begin busy_clk++; if (u_blk.ms_st != 0) fill_clk++; end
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
/* lightmap words after 10 clocks */
always @(posedge clk)
    if (l_req && !l_valid)
    begin
        automatic int a = {l_addr, 2'd0};
        repeat (9) @(posedge clk);
        l_valid <= 1;
        l_data  <= lmem.exists(a) ? lmem[a] : 0;
        @(posedge clk);
        l_valid <= 0;
        lreads++;
    end
always @(posedge clk)
    if (w_req)
    begin
        writes++;
        for (int k = 0; k < 4; k++) if (w_be[k]) got[{w_addr, 2'd0} + k] = w_data[8*k +: 8];
    end
task automatic send(input [63:0] d);
    @(negedge clk); while (c_full) @(negedge clk); c_data <= d; c_we <= 1; @(posedge clk); #1 c_we <= 0;
endtask
initial
begin
    automatic int fd, r, a, b, start = 0, match = 0, diff = 0, miss = 0, total = 0, ncmd = 0;
    string k;
    fd = $fopen("blocks.txt", "r");
    while (!$feof(fd)) begin r = $fgets(k, fd); if (k.len() > 2) lines.push_back(k); end
    $fclose(fd);
    foreach (lines[i]) if (lines[i][0] == "M") begin r = $sscanf(lines[i], "M %h %h", a, b); mem[a] = b; end
/* the colormap copied to a 32-byte boundary (as the port does), the unit given that address */
    foreach (lines[i]) if (lines[i].substr(0, 3) == "P 9 ") begin r = $sscanf(lines[i], "P 9 %h", cmap); break; end
    for (int x = 0; x < CM_SIZE; x++) if (mem.exists(cmap + x)) mem[CM_NEW + x] = mem[cmap + x];
    #100 rst_n = 1;
    send({2'b01, 26'd0, 4'd9, CM_NEW});
    send({2'b00, 62'd0});
    @(posedge clk); @(posedge clk); while (busy) @(posedge clk);
    $display("colormap loaded: %0d clocks", busy_clk);
    busy_clk = 0; fill_clk = 0; fills = 0;
    foreach (lines[i])
    begin
        if (lines[i][0] == "G")
        begin
            exp_px.delete(); got.delete(); lmem.delete();
            for (int j = start; j < i; j++)
            begin
                if (lines[j][0] == "L") begin r = $sscanf(lines[j], "L %h %h", a, b); lmem[a] = b; end
                if (lines[j][0] == "W") begin r = $sscanf(lines[j], "W %h %h", a, b); exp_px[a] = b; end
            end
            for (int j = start; j < i; j++)
                if (lines[j][0] == "P") begin r = $sscanf(lines[j], "P %d %h", a, b); if (a == 9) b = CM_NEW; send({2'b01, 26'd0, a[3:0], b[31:0]}); end
            send({2'b11, 62'd0});
            @(posedge clk); @(posedge clk); while (busy) @(posedge clk);
            foreach (exp_px[x]) if (!got.exists(x)) miss++; else if (got[x] == exp_px[x]) match++; else diff++;
            r = $sscanf(lines[i], "G %d", a); model_clk += a;
            ncmd++;
            start = i + 1;
        end
    end
    total = match + diff + miss;
    $display("commands %0d, pixels %0d: same %0d (%.2f %%), different %0d, not written %0d", ncmd, total, match, 100.0 * match / total, diff, miss);
    $display("busy clocks %0d (model %0d): %.3f pixels per clock; line fills %0d (%0d clocks), lightmap reads %0d, word writes %0d",
             busy_clk, model_clk, real'(total) / busy_clk, fills, fill_clk, lreads, writes);
    $finish;
end
endmodule
