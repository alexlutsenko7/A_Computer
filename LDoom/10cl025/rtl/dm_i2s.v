/* dm_i2s -- LDoom: the sound as an I2S slave transmitter for the ESP32's Bluetooth */
/* */
/* As bt_i2s.v (LSpectrum), but for a ready 16-bit signed sample: the ESP32 is the I2S master */
/* (BCLK, LRCK), Philips format, MSB one BCLK after the LRCK edge, the same sample in both */
/* channels. BCLK / LRCK are synchronised to clk; the sample is taken at the left word's start. */
`default_nettype none

module dm_i2s (
    input  wire        clk,
    input  wire        rst_n,
/* signed, stable between changes */
    input  wire [15:0] sample,
/* from the ESP32 (asynchronous) */
    input  wire        i2s_bclk,
    input  wire        i2s_lrck,
    output reg         i2s_data
);

/* the synchronisers, BCLK's last level */
reg  [2:0] bclk_s;
reg  [1:0] lrck_s;
reg        lrck_q;
/* the edges of BCLK */
wire bclk_rise = bclk_s[1] && !bclk_s[2];
wire bclk_fall = !bclk_s[1] && bclk_s[2];
/* a word starts at the rising BCLK after an LRCK change */
wire word_start = bclk_rise && (lrck_s[1] != lrck_q);
reg  [15:0] sr;
reg  [15:0] held;
/* reset: silence */
always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
        bclk_s   <= 3'd0;
/* no word yet */
        lrck_s   <= 2'd0;
        lrck_q   <= 1'b0;
        sr       <= 16'd0;
/* nothing to send */
        held     <= 16'd0;
        i2s_data <= 1'b0;
    end
    else
    begin
        bclk_s <= {bclk_s[1:0], i2s_bclk};
/* LRCK */
        lrck_s <= {lrck_s[0], i2s_lrck};
/* LRCK is sampled at the rising BCLK */
        if (bclk_rise)
        begin
            lrck_q <= lrck_s[1];
        end
/* the left word's start takes the sample for both words */
        if (word_start && !lrck_s[1])
        begin
            held <= sample;
            sr   <= sample;
        end
/* the right word: the same sample */
        else if (word_start)
        begin
            sr <= held;
        end
/* the next bit at the falling BCLK */
        else if (bclk_fall)
        begin
            i2s_data <= sr[15];
            sr       <= {sr[14:0], 1'b0};
        end
    end

endmodule

`default_nettype wire
