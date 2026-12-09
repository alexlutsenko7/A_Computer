/* dm_video -- LDoom: the frame buffer (320 x 200, one byte per pixel, in the SDRAM) on VGA */
/* */
/* 640 x 480 @ 60 Hz (pclk 25.208 MHz, 800 x 525): each picture pixel is 2 x 2 screen pixels, the */
/* 640 x 400 picture between screen lines 40 and 439, black above and below. */
/* */
/* Fetch (clk_sd): two line buffers in one block RAM (512 x 16, written at clk_sd, read at pclk). */
/* While picture line y is on the screen (two screen lines, 63.5 us), line y + 1 is read into */
/* the other buffer: 10 run reads of 16 words from the SDRAM (dm_bus). Line 0 is read during */
/* screen line 38. The pixel side asks for a line with a toggle and the line's number (stable */
/* long before the toggle is seen). */
/* Frame switch: the CPU writes the next frame's address (R_VBASE, clk domain); it is taken at */
/* screen line 440, after the picture, so a frame is never shown half old, half new. The CPU */
/* sees "not taken yet" until then (vb_pending) and a frame counter. */
/* Palette (256 x 24 bits, written by the CPU at clk, read at pclk), then a 2 x 2 ordered */
/* dither to the I/O board's 4 bits per colour: each picture pixel covers 2 x 2 screen pixels, */
/* which get the four thresholds, so the eye sees about 6 bits per colour. */
`default_nettype none

module dm_video #(
/* the picture: its first screen line, its lines (each shown twice), the screen line its line 0 is */
/* read in, the screen line the next frame is taken at (LDoom: 320 x 200 between lines 40 and 439) */
    parameter [9:0] PIC_TOP  = 10'd40,
    parameter [7:0] PIC_LINES = 8'd200,
    parameter [9:0] FETCH0   = 10'd38,
    parameter [9:0] SWITCH   = 10'd440
) (
/* CPU side */
    input  wire        clk,
    input  wire        rst_n,
    input  wire        vb_we,
    input  wire [24:0] vb_addr,
    output wire        vb_pending,
    output reg  [15:0] frames,
    input  wire        pal_we,
    input  wire [7:0]  pal_index,
    input  wire [23:0] pal_rgb,

/* SDRAM side (dm_bus's frame fetch port) */
    input  wire        clk_sd,
    input  wire        rst_sd_n,
    output reg         f_req,
    output reg  [24:0] f_addr,
    input  wire        f_stb,
    input  wire [15:0] f_data,
    input  wire        f_done,

/* screen */
    input  wire        pclk,
    input  wire        prst_n,
    output reg  [3:0]  r,
    output reg  [3:0]  g,
    output reg  [3:0]  b,
    output reg         hsync,
    output reg         vsync,
    output reg         active
);

/* the VGA mode: 640 x 480 in 800 x 525 */
localparam [9:0] H_ACT = 10'd640;
localparam [9:0] H_MAX = 10'd799;
localparam [9:0] V_ACT = 10'd480;
localparam [9:0] V_MAX = 10'd524;
localparam [9:0] HS_BEG = 10'd656;
localparam [9:0] HS_END = 10'd752;
localparam [9:0] VS_BEG = 10'd490;
localparam [9:0] VS_END = 10'd492;
/* the picture's lines on the screen; line 0's fetch; the frame switch */
localparam [9:0] PIC_END = PIC_TOP + {1'b0, PIC_LINES, 1'b0};
/* picture lines, bytes per line, runs of 32 bytes per line */
localparam [8:0] LINE_BYTES = 9'd320;
localparam [3:0] RUNS = 4'd10;
localparam [5:0] RUN_BYTES = 6'd32;
/* a run's 16 words: its place in the line buffer */
localparam integer RUN_SHIFT = 4;
/* a run's last word */
localparam [3:0] RUN_LAST = 4'd15;
/* the dither's four thresholds (in 8-bit colour units: quarters of a 4-bit step) */
localparam [7:0] D00 = 8'd0;
localparam [7:0] D01 = 8'd8;
localparam [7:0] D10 = 8'd12;
localparam [7:0] D11 = 8'd4;
/* the largest 4-bit value */
localparam [3:0] C_MAX = 4'hF;

/* the fetch side's frame-taken toggle and frame toggle (declared here: the CPU side reads them) */
reg         vt_taken;
reg         fr_tgl;

/* ---- CPU side: the next frame's address, its toggle; the taken toggle comes back ---- */
reg  [24:0] vb_next;
reg         vb_tgl;
reg  [1:0]  vt_back_s;
/* the frame counter's toggle from the fetch side */
reg  [2:0]  fr_s;
always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
/* no frame address yet */
        vb_next   <= 25'd0;
        vb_tgl    <= 1'b0;
        vt_back_s <= 2'b00;
/* the frame toggle's synchroniser */
        fr_s      <= 3'd0;
        frames    <= 16'd0;
    end
    else
    begin
/* a new address (one written while the last is not taken yet replaces it) */
        if (vb_we)
        begin
            vb_next <= vb_addr;
            if (!vb_pending)
            begin
/* a new frame wanted */
                vb_tgl <= !vb_tgl;
            end
        end
        fr_s <= {fr_s[1:0], fr_tgl};
/* a frame was switched */
        if (fr_s[2] != fr_s[1])
        begin
            frames <= frames + 16'd1;
        end
        vt_back_s <= {vt_back_s[0], vt_taken};
    end
/* written, not taken yet */
assign vb_pending = (vb_tgl != vt_back_s[1]);

/* ---- palette: written at clk, read at pclk ---- */
reg  [23:0] pal [0:255];
always @(posedge clk)
    if (pal_we)
    begin
/* an entry */
        pal[pal_index] <= pal_rgb;
    end

/* ---- line buffers: written at clk_sd, read at pclk ---- */
reg  [15:0] lbuf [0:511];
reg  [8:0]  lb_wa;
reg         lb_we;
/* its data */
reg  [15:0] lb_wd;
always @(posedge clk_sd)
    if (lb_we)
    begin
/* a word of a line */
        lbuf[lb_wa] <= lb_wd;
    end

/* ---- pixel side: timing, requests ---- */
reg  [9:0]  hc, vc;
/* the fetch request: toggle, the line, its buffer; the frame switch toggle */
reg         rq_tgl;
reg  [7:0]  rq_line;
reg         sw_tgl;
/* reset: the counters at 0 */
always @(posedge pclk or negedge prst_n)
    if (!prst_n)
    begin
        hc      <= 10'd0;
/* the first line */
        vc      <= 10'd0;
        rq_tgl  <= 1'b0;
        rq_line <= 8'd0;
/* no switch yet */
        sw_tgl  <= 1'b0;
    end
    else
    begin
/* the counters */
        if (hc == H_MAX)
        begin
            hc <= 10'd0;
            vc <= (vc == V_MAX) ? 10'd0 : vc + 10'd1;
        end
        else
        begin
/* the next pixel */
            hc <= hc + 10'd1;
        end
/* at the start of a screen line: line 0 before the picture, line y + 1 with the first */
/* screen line of y, the frame switch after the picture */
        if (hc == 10'd0)
        begin
            if (vc == FETCH0)
            begin
                rq_line <= 8'd0;
/* line 0 of the next frame */
                rq_tgl  <= !rq_tgl;
            end
            else if ((vc >= PIC_TOP) && (vc < PIC_END) && !vc[0] && (((vc - PIC_TOP) >> 1) < (PIC_LINES - 1)))
            begin
                rq_line <= ((vc - PIC_TOP) >> 1) + 8'd1;
/* the next picture line */
                rq_tgl  <= !rq_tgl;
            end
            if (vc == SWITCH)
            begin
                sw_tgl <= !sw_tgl;
            end
        end
    end

/* ---- fetch side (clk_sd) ---- */
reg  [2:0]  rq_s, sw_s;
reg  [1:0]  vt_s;
reg  [24:0] base;
/* the line, its run, the word in the run, busy */
reg  [7:0]  f_line;
reg  [3:0]  f_run;
reg  [3:0]  f_word;
/* busy */
reg         f_busy;
always @(posedge clk_sd or negedge rst_sd_n)
    if (!rst_sd_n)
    begin
/* the synchronisers */
        rq_s     <= 3'd0;
        sw_s     <= 3'd0;
        vt_s     <= 2'b00;
/* frame address 0 */
        base     <= 25'd0;
        vt_taken <= 1'b0;
        fr_tgl   <= 1'b0;
/* no line fetched */
        f_line   <= 8'd0;
        f_run    <= 4'd0;
        f_word   <= 4'd0;
/* idle */
        f_busy   <= 1'b0;
        f_req    <= 1'b0;
        f_addr   <= 25'd0;
/* nothing written */
        lb_we    <= 1'b0;
        lb_wa    <= 9'd0;
        lb_wd    <= 16'd0;
    end
    else
    begin
/* the toggles, synchronised */
        rq_s  <= {rq_s[1:0], rq_tgl};
        sw_s  <= {sw_s[1:0], sw_tgl};
        vt_s  <= {vt_s[0], vb_tgl};
/* one-clock write */
        lb_we <= 1'b0;
/* the frame switch: the newest address written by the CPU */
        if (sw_s[2] != sw_s[1])
        begin
            fr_tgl <= !fr_tgl;
            if (vt_s[1] != vt_taken)
            begin
/* the newest address */
                base     <= vb_next;
                vt_taken <= vt_s[1];
            end
        end
/* a line asked for: its runs one after the other */
        if ((rq_s[2] != rq_s[1]) && !f_busy)
        begin
            f_busy <= 1'b1;
            f_line <= rq_line;
/* its first run */
            f_run  <= 4'd0;
            f_word <= 4'd0;
            f_req  <= 1'b1;
/* the line's address in the frame */
            f_addr <= base + (rq_line * LINE_BYTES);
        end
/* a word into the buffer of the line's parity */
        if (f_stb)
        begin
            lb_we  <= 1'b1;
            lb_wa  <= {f_line[0], 8'd0} + ({4'd0, f_run} << RUN_SHIFT) + {5'd0, f_word};
/* the word */
            lb_wd  <= f_data;
            f_word <= f_word + 4'd1;
/* the run's last word: the bus starts its next run on the clock after f_done, so the next */
/* address (or the end of the request) must be there before f_done */
            if (f_word == RUN_LAST)
            begin
                if (f_run == (RUNS - 4'd1))
                begin
/* the line's last run: no more */
                    f_req <= 1'b0;
                end
                else
                begin
/* the next 32 bytes */
                    f_addr <= f_addr + RUN_BYTES;
                end
            end
        end
/* a run is done: the next, or the line is */
        if (f_done)
        begin
            if (f_run == (RUNS - 4'd1))
            begin
/* the line is in its buffer */
                f_busy <= 1'b0;
            end
            else
            begin
/* the next run's words */
                f_run  <= f_run + 4'd1;
                f_word <= 4'd0;
            end
        end
    end

/* ---- pixel out: line buffer -> byte -> palette -> dither (four clocks, the syncs delayed alike) ---- */
/* the picture's line and column of this screen pixel */
wire [8:0]  src_y = (vc - PIC_TOP) >> 1;
wire [8:0]  src_x = hc[9:1];
wire        in_pic = (vc >= PIC_TOP) && (vc < PIC_END) && (hc < H_ACT);
/* the pixel pipeline's registers */
reg  [15:0] lb_q;
reg  [7:0]  idx;
reg  [23:0] rgb;
/* the picture area, active area and the syncs, delayed */
reg  [3:0]  pic_d, act_d, hs_d, vs_d;
reg  [1:0]  ph1, ph2, ph3;
reg         lo1;
/* a colour plus the threshold, as 4 bits */
function [3:0] dith(input [7:0] c, input [7:0] t);
    reg [8:0] s;
    begin
        s = {1'b0, c} + {1'b0, t};
/* clipped at the top */
        dith = s[8] ? C_MAX : s[7:4];
    end
endfunction
/* the threshold of a screen pixel */
function [7:0] thr(input [1:0] p);
    begin
        case (p)
            2'b00: thr = D00;
/* the four thresholds */
            2'b01: thr = D01;
            2'b10: thr = D10;
            default: thr = D11;
        endcase
    end
endfunction
/* 1: the word, 2: the byte */
always @(posedge pclk)
begin
/* 1: the line buffer's word (the line's parity, the column's pair) */
    lb_q <= lbuf[{src_y[0], src_x[8:1]}];
    lo1  <= !src_x[0];
    ph1  <= {vc[0], hc[0]};
/* 2: the byte, the palette entry */
    idx  <= lo1 ? lb_q[7:0] : lb_q[15:8];
    ph2  <= ph1;
/* the picture and the syncs, delayed */
    pic_d <= {pic_d[2:0], in_pic};
    act_d <= {act_d[2:0], (hc < H_ACT) && (vc < V_ACT)};
    hs_d  <= {hs_d[2:0], (hc >= HS_BEG) && (hc < HS_END)};
/* the vertical sync */
    vs_d  <= {vs_d[2:0], (vc >= VS_BEG) && (vc < VS_END)};
end
always @(posedge pclk)
begin
/* 3: the palette's colour */
    rgb    <= pal[idx];
    ph3    <= ph2;
/* 4: dithered; black outside the picture */
    r      <= pic_d[3] ? dith(rgb[23:16], thr(ph3)) : 4'd0;
    g      <= pic_d[3] ? dith(rgb[15:8], thr(ph3)) : 4'd0;
    b      <= pic_d[3] ? dith(rgb[7:0], thr(ph3)) : 4'd0;
/* the active area */
    active <= act_d[3];
    hsync  <= !hs_d[3];
    vsync  <= !vs_d[3];
end

endmodule

`default_nettype wire
