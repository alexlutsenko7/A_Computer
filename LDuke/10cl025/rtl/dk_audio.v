/* dk_audio -- LDuke: the sound effects' FIFO, the OPL2 (the game's MIDI music) and their mix */
/* */
/* clk = 66 MHz (the CPU's clock). */
/* Sound effects: the CPU mixes them (sw/port/lduke_sound.c) and writes 16-bit samples into a */
/* 1024-place FIFO; one comes out at 11025 Hz (a DDS); an empty FIFO gives silence. sfx_free */
/* tells the CPU how much room there is. */
/* Music: the OPL2 (JTOPL's jtopl2, unchanged, clock enable 3.579545 MHz as the AdLib's crystal). */
/* The CPU writes {address bit, byte} into a 256-place FIFO (opl_full: no room); the writes go to */
/* the chip one at a time with the original chip's spacing: 12 of its clocks after an address */
/* write, 84 after a data write. */
/* Out: the two added (16 bits, clipped), for the audio pin's DAC and the Bluetooth I2S. */
`default_nettype none

module dk_audio (
    input  wire        clk,
    input  wire        rst_n,
/* sound effects */
    input  wire        sfx_we,
    input  wire [15:0] sfx_data,
    output reg  [11:0] sfx_free,
/* OPL2 writes: [8] address bit (0: register number, 1: data), [7:0] the byte */
    input  wire        opl_we,
    input  wire [8:0]  opl_data,
    output wire        opl_full,
/* the mix, signed */
    output reg  [15:0] mix
);

/* DDS steps at 66 MHz: 3.579545 MHz and 11025 Hz (x 2^32) */
localparam [31:0] OPL_STEP = 32'd232939829;
localparam [31:0] SFX_STEP = 32'd717455;
/* the FIFOs' sizes */
localparam [10:0] SFX_SIZE = 11'd1024;
localparam [8:0]  OPL_SIZE = 9'd256;
/* "full" two places early: the CPU writes register and data as a pair */
localparam [8:0]  OPL_SPARE = 9'd2;
/* the OPL2's reset (its clocks), the waits after an address and a data write */
localparam [7:0] OPL_RST = 8'd64;
localparam [7:0] W_ADDR = 8'd12;
localparam [7:0] W_DATA = 8'd84;
/* 16-bit limits */
localparam signed [16:0] S_MAX = 17'sd32767;
localparam signed [16:0] S_MIN = -17'sd32768;

/* ---- the two DDSs ---- */
reg  [31:0] dds_o, dds_s;
reg         cen, tick;
always @(posedge clk)
begin
/* the two clock enables */
    {cen, dds_o}  <= {1'b0, dds_o} + {1'b0, OPL_STEP};
    {tick, dds_s} <= {1'b0, dds_s} + {1'b0, SFX_STEP};
end

/* ---- sound effects FIFO ---- */
reg  [15:0] sfx_mem [0:1023];
reg  [9:0]  s_wp, s_rp;
reg  [10:0] s_cnt;
/* the sample out */
reg  [15:0] s_q;
reg  [15:0] s_out;
/* the FIFO held a sample one clock ago: s_q is that sample (the RAM reads one clock late) */
reg         s_avail;
wire        s_pop = tick && s_avail && (s_cnt != 11'd0);
always @(posedge clk)
begin
/* written while there is room */
    if (sfx_we && (s_cnt != SFX_SIZE))
    begin
        sfx_mem[s_wp] <= sfx_data;
    end
/* the oldest sample, ready for the next tick */
    s_q <= sfx_mem[s_rp];
end
always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
/* empty */
        s_wp     <= 10'd0;
        s_rp     <= 10'd0;
        s_cnt    <= 11'd0;
/* silence */
        s_out    <= 16'd0;
        s_avail  <= 1'b0;
        sfx_free <= {1'b0, SFX_SIZE};
    end
    else
    begin
/* in; out at 11025 Hz (silence when empty) */
        if (sfx_we && (s_cnt != SFX_SIZE))
        begin
            s_wp <= s_wp + 10'd1;
        end
        s_avail <= (s_cnt != 11'd0) && !s_pop;
/* a sample out at 11025 Hz */
        if (tick)
        begin
            s_out <= s_pop ? s_q : 16'd0;
        end
        if (s_pop)
        begin
/* the next one */
            s_rp <= s_rp + 10'd1;
        end
        s_cnt    <= s_cnt + ((sfx_we && (s_cnt != SFX_SIZE)) ? 11'd1 : 11'd0) - (s_pop ? 11'd1 : 11'd0);
        sfx_free <= {1'b0, SFX_SIZE} - {1'b0, s_cnt};
    end

/* ---- OPL FIFO and the writer ---- */
reg  [8:0]  opl_mem [0:255];
reg  [7:0]  o_wp, o_rp;
reg  [8:0]  o_cnt;
/* the write being read, the wait, the chip's write */
reg  [8:0]  o_q;
reg  [7:0]  o_rst_cnt;
reg  [7:0]  o_wait;
/* one clock long */
reg         o_wr;
reg  [8:0]  o_cur;
/* the FIFO held a write one clock ago (o_q is valid) */
reg         o_avail;
/* the chip in reset */
wire        o_rst = (o_rst_cnt != 8'd0);
assign opl_full = (o_cnt >= (OPL_SIZE - OPL_SPARE));
/* a write goes to the chip now */
wire        o_take = !o_rst && (o_wait == 8'd0) && !o_wr && o_avail && (o_cnt != 9'd0);
always @(posedge clk)
begin
    if (opl_we && (o_cnt != OPL_SIZE))
    begin
/* written while there is room */
        opl_mem[o_wp] <= opl_data;
    end
/* the oldest write, ready */
    o_q <= opl_mem[o_rp];
end
always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
/* empty */
        o_wp      <= 8'd0;
        o_rp      <= 8'd0;
        o_cnt     <= 9'd0;
/* the chip held in reset */
        o_rst_cnt <= OPL_RST;
        o_wait    <= 8'd0;
        o_wr      <= 1'b0;
/* nothing to write */
        o_cur     <= 9'd0;
        o_avail   <= 1'b0;
    end
    else
    begin
        o_wr    <= 1'b0;
/* the write is valid one clock after it is in */
        o_avail <= (o_cnt != 9'd0) && !o_take;
/* the chip's reset counts its clocks */
        if (o_rst && cen)
        begin
            o_rst_cnt <= o_rst_cnt - 8'd1;
        end
        if (opl_we && (o_cnt != OPL_SIZE))
        begin
/* in */
            o_wp <= o_wp + 8'd1;
        end
/* the wait after a write counts the chip's clocks */
        if ((o_wait != 8'd0) && cen)
        begin
            o_wait <= o_wait - 8'd1;
        end
/* the next write: one clock long */
        if (o_take)
        begin
            o_wr   <= 1'b1;
            o_cur  <= o_q;
/* out */
            o_rp   <= o_rp + 8'd1;
            o_wait <= o_q[8] ? W_DATA : W_ADDR;
        end
        o_cnt <= o_cnt + ((opl_we && (o_cnt != OPL_SIZE)) ? 9'd1 : 9'd0) -
                 (o_take ? 9'd1 : 9'd0);
    end

/* the OPL2 */
wire signed [15:0] opl_snd;
wire               opl_sample;
jtopl2 u_opl (
    .rst    (o_rst),
    .clk    (clk),
    .cen    (cen),
    .din    (o_cur[7:0]),
    .addr   (o_cur[8]),
    .cs_n   (!o_wr),
    .wr_n   (!o_wr),
    .dout   (),
    .irq_n  (),
    .snd    (opl_snd),
    .sample (opl_sample)
);

/* ---- the mix ---- */
reg  signed [15:0] o_hold;
wire signed [16:0] sum = {o_hold[15], o_hold} + {s_out[15], s_out};
always @(posedge clk or negedge rst_n)
/* reset: silence */
    if (!rst_n)
    begin
        o_hold <= 16'sd0;
        mix    <= 16'd0;
    end
    else
    begin
/* the OPL2's newest sample */
        if (opl_sample)
        begin
            o_hold <= opl_snd;
        end
/* clipped to 16 bits */
        mix <= (sum > S_MAX) ? S_MAX[15:0] : ((sum < S_MIN) ? S_MIN[15:0] : sum[15:0]);
    end

endmodule

`default_nettype wire
