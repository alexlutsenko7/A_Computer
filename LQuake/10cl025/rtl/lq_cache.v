/* lq_cache -- LQuake: a direct-mapped cache of 32-byte lines for the drawing units (lq_accel owns it, the units */
/* that use it in turn reach it through lq_accel) */
/* */
/* Read: the address ra is taken every clock (the unit gives the held address while it waits); one clock */
/* later q is that word and hit says whether its line is in the cache. */
/* Write: a word with byte enables (a unit's line fill, or its own write into a line it holds); t_we marks a */
/* line as held (after its last word). */
/* Flush: every line invalid at once: the tags carry the epoch they were written in, a flush starts the next */
/* epoch; when the epoch wraps (every 256 flushes) and after reset the tags are cleared one per clock (busy). */
`default_nettype none

module lq_cache #(
/* lines (log 2): 8 = 8 KB, 7 = 4 KB */
    parameter integer LINE_BITS = 8
) (
    input  wire        clk,
    input  wire        rst_n,
/* flush */
    input  wire        flush,
    output wire        busy,
/* read */
    input  wire [24:0] ra,
    output reg  [31:0] q,
    output wire        hit,
/* write */
    input  wire        w_we,
    input  wire [24:2] w_addr,
    input  wire [3:0]  w_be,
    input  wire [31:0] w_d,
/* a line held */
    input  wire        t_we,
    input  wire [24:5] t_line
);

/* the tag's width: the address above the index */
localparam integer TAG_W = 20 - LINE_BITS;
/* the epoch's width */
localparam integer EP_W = 8;

/* ---- data: four byte lanes ---- */
reg  [7:0]  d0 [0:(8<<LINE_BITS)-1];
reg  [7:0]  d1 [0:(8<<LINE_BITS)-1];
reg  [7:0]  d2 [0:(8<<LINE_BITS)-1];
reg  [7:0]  d3 [0:(8<<LINE_BITS)-1];
wire [LINE_BITS+2:0] wi = w_addr[4+LINE_BITS:2];
wire [LINE_BITS+2:0] ri = ra[4+LINE_BITS:2];
always @(posedge clk)
begin
/* the lanes written */
    if (w_we && w_be[0])
    begin
        d0[wi] <= w_d[7:0];
    end
    if (w_we && w_be[1])
    begin
        d1[wi] <= w_d[15:8];
    end
    if (w_we && w_be[2])
    begin
        d2[wi] <= w_d[23:16];
    end
    if (w_we && w_be[3])
    begin
        d3[wi] <= w_d[31:24];
    end
/* the word read */
    q <= {d3[ri], d2[ri], d1[ri], d0[ri]};
end

/* ---- tags: {valid, epoch, tag} ---- */
reg  [TAG_W+EP_W:0] tags [0:(1<<LINE_BITS)-1];
reg  [TAG_W+EP_W:0] tq;
reg  [24:0] ra_q;
reg  [EP_W-1:0] ep;
reg         sw_run;
reg  [LINE_BITS-1:0] sw_i;
always @(posedge clk)
begin
/* the sweep clears, else a line is marked */
    if (sw_run)
    begin
        tags[sw_i] <= {(TAG_W+EP_W+1){1'b0}};
    end
    else if (t_we)
    begin
        tags[t_line[4+LINE_BITS:5]] <= {1'b1, ep, t_line[24:5+LINE_BITS]};
    end
/* the tag of the address read, and the address */
    tq   <= tags[ra[4+LINE_BITS:5]];
    ra_q <= ra;
end
assign hit = (tq == {1'b1, ep, ra_q[24:5+LINE_BITS]});

/* ---- the epoch and the sweep ---- */
always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
        ep     <= {EP_W{1'b0}};
        sw_run <= 1'b1;
        sw_i   <= {LINE_BITS{1'b0}};
    end
    else
    begin
/* a flush: the next epoch; the wrap: a sweep */
        if (flush && !sw_run)
        begin
            ep <= ep + 1'b1;
            if (&ep)
            begin
                sw_run <= 1'b1;
                sw_i   <= {LINE_BITS{1'b0}};
            end
        end
        if (sw_run)
        begin
            sw_i <= sw_i + 1'b1;
            if (&sw_i)
            begin
                sw_run <= 1'b0;
            end
        end
    end
assign busy = sw_run;

endmodule

`default_nettype wire
