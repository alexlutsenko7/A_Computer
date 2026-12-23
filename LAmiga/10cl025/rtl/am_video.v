/* am_video -- LAmiga: the Amiga's picture with the ESP32's OSD on the I/O board's VGA (4 bits per */
/* colour). */
/* */
/* The Minimig core line-doubles itself (amber.v): its picture comes at 28 MHz with 31 kHz lines, */
/* 8 bits per colour, syncs active low; PAL = 625 lines at 49.9 Hz (close to 720 x 576 at 50 Hz), */
/* NTSC = 525 lines at 59.9 Hz (close to 640 x 480). The colours lose their low 4 bits: OCS / ECS */
/* pictures (4 bits per colour) are exact, AGA's 24-bit colours are rounded down. */
/* */
/* OSD (as the other machines'): 32 x 24 characters of 16 x 16 pixels, white on blue, bit 7 of a */
/* character = inverse; osd_full = 0 shows the bottom row only. Its place is the middle of the */
/* frame as measured from the syncs: line length and sync pulse, frame length and vertical sync. */
/* Text, font and pixel take 2 clocks; picture and syncs are delayed to match. */
`default_nettype none

module am_video #(
    parameter FONT_HEX = "font.hex"
)(
/* the core's picture (clk28) */
    input  wire       clk28,
    input  wire [7:0] red,
    input  wire [7:0] green,
    input  wire [7:0] blue,
    input  wire       hs_n,
    input  wire       vs_n,
/* OSD text write port and state (tape loader clock) */
    input  wire       osd_wclk,
    input  wire       osd_we,
    input  wire [9:0] osd_waddr,
    input  wire [7:0] osd_wdata,
    input  wire       osd_on,
    input  wire       osd_full,
/* to the pins */
    output reg  [3:0] vga_r = 4'd0,
    output reg  [3:0] vga_g = 4'd0,
    output reg  [3:0] vga_b = 4'd0,
    output reg        vga_hs = 1'b1,
    output reg        vga_vs = 1'b1
);

/* OSD: 512 x 384 pixels; its last text row */
localparam [10:0] OSD_W = 11'd512;
localparam [10:0] OSD_H = 11'd384;
localparam [4:0]  OSD_LAST_ROW = 5'd23;
/* blue level of the OSD's background; white */
localparam [3:0]  BLUE_BACK = 4'hC;
localparam [3:0]  WHITE = 4'hF;
/* counters' limits */
localparam [10:0] CNT_MAX = 11'd2047;

/* ---- measuring (clk28) ---- */
/* the syncs a clock ago; pixel and line counters */
reg         hs_d = 1'b1;
reg         vs_d = 1'b1;
/* a vertical sync began since the last line start */
reg         vs_seen = 1'b0;
reg  [10:0] x = 11'd0;
reg  [10:0] y = 11'd0;
/* measured: line length, its sync pulse; frame length in lines, its vertical sync in lines */
reg  [10:0] hlen = 11'd0;
reg  [10:0] hs_len = 11'd0;
reg  [10:0] vlen = 11'd0;
reg  [10:0] vs_len = 11'd0;
/* the OSD's place: first pixel and first line */
reg  [10:0] osd_x0 = 11'd0;
reg  [10:0] osd_y0 = 11'd0;
/* position inside the OSD */
wire [10:0] ox = x - osd_x0;
wire [10:0] oy = y - osd_y0;
/* inside the OSD; its last row */
wire        in_o = (x >= osd_x0) && (ox < OSD_W) && (y >= osd_y0) && (oy < OSD_H) && (hlen > OSD_W) && (vlen > OSD_H);
wire        row23 = oy[8:4] == OSD_LAST_ROW;

always @(posedge clk28)
begin
    hs_d <= hs_n;
    vs_d <= vs_n;
/* a vertical sync started: the next line is a frame's first */
    if (vs_d && !vs_n)
    begin
        vs_seen <= 1'b1;
    end
/* a line starts with its sync pulse */
    if (hs_d && !hs_n)
    begin
        hlen <= x;
        x    <= 11'd0;
/* lines: a frame starts at the line after its vertical sync began */
        if (vs_seen || (vs_d && !vs_n))
        begin
            vs_seen <= 1'b0;
            vlen    <= y;
            y       <= 11'd0;
        end
        else if (y != CNT_MAX)
        begin
            y <= y + 11'd1;
        end
    end
    else if (x != CNT_MAX)
    begin
        x <= x + 11'd1;
    end
/* the pulses' lengths */
    if (!hs_d && hs_n)
    begin
        hs_len <= x;
    end
    if (!vs_d && vs_n)
    begin
        vs_len <= y;
    end
/* the OSD in the middle of what follows the syncs */
    osd_x0 <= hs_len + ((hlen - hs_len - OSD_W) >> 1);
    osd_y0 <= vs_len + ((vlen - vs_len - OSD_H) >> 1);
end

/* ---- text, font, pixel ---- */
/* the OSD's text and font */
reg  [7:0] txt [0:1023];
reg  [7:0] font [0:2047];
initial
begin
    $readmemh(FONT_HEX, font);
end

/* the text is written by the tape loader */
always @(posedge osd_wclk)
    if (osd_we)
    begin
        txt[osd_waddr] <= osd_wdata;
    end

/* character, font row, inverse, column; inside, last row; OSD state synchronised */
reg  [7:0] tq = 8'd0;
reg  [7:0] fq = 8'd0;
reg  [3:0] frow_d1 = 4'd0;
reg        inv_d = 1'b0;
reg  [3:0] col_d1 = 4'd0;
reg  [3:0] col_d2 = 4'd0;
reg  [1:0] in_d = 2'd0;
reg  [1:0] row_d = 2'd0;
reg  [1:0] on_s = 2'd0;
reg  [1:0] full_s = 2'd0;
/* the picture and syncs delayed by 2 clocks */
reg  [11:0] rgb_d1 = 12'd0;
reg  [11:0] rgb_d2 = 12'd0;
reg  [1:0]  sync_d1 = 2'b11;
reg  [1:0]  sync_d2 = 2'b11;

always @(posedge clk28)
begin
/* the OSD state */
    on_s    <= {on_s[0], osd_on};
    full_s  <= {full_s[0], osd_full};
/* the character, its font row */
    tq      <= txt[{oy[8:4], ox[8:4]}];
    frow_d1 <= oy[3:0];
    fq      <= font[{tq[6:0], frow_d1}];
/* inverse, the pixel's column */
    inv_d   <= tq[7];
    col_d1  <= ox[3:0];
    col_d2  <= col_d1;
/* inside the OSD, its last row */
    in_d    <= {in_d[0], in_o};
    row_d   <= {row_d[0], row23};
/* the picture's top 4 bits of each colour, and the syncs */
    rgb_d1  <= {red[7:4], green[7:4], blue[7:4]};
    rgb_d2  <= rgb_d1;
    sync_d1 <= {hs_n, vs_n};
    sync_d2 <= sync_d1;
end

/* the OSD is shown here; its pixel */
wire osd_here = in_d[1] && on_s[1] && (full_s[1] || row_d[1]);
wire opix = fq[~col_d2[3:1]] ^ inv_d;

/* the pins' registers */
always @(posedge clk28)
begin
    if (osd_here)
    begin
/* white on blue */
        vga_r <= opix ? WHITE : 4'd0;
        vga_g <= opix ? WHITE : 4'd0;
        vga_b <= opix ? WHITE : BLUE_BACK;
    end
    else
    begin
/* the Amiga's picture */
        vga_r <= rgb_d2[11:8];
        vga_g <= rgb_d2[7:4];
        vga_b <= rgb_d2[3:0];
    end
/* the syncs */
    vga_hs <= sync_d2[1];
    vga_vs <= sync_d2[0];
end

endmodule

/* other files keep the default net type */
`default_nettype wire
