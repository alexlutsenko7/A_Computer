/* lq_audio -- LQuake: the sound FIFO (LDoom's dm_audio without the OPL2: Quake II's music is CD audio) */
/* */
/* clk = 66 MHz (the CPU's clock). */
/* The CPU mixes the game's sound (sw/port/q2_snd.c) and writes 16-bit samples into a 512-place FIFO; one */
/* comes out at 11025 Hz (a DDS); an empty FIFO gives silence. sfx_free tells the CPU how much room there */
/* is. The OPL port reads "not full" and is not used. */
/* Out: 16 bits, for the audio pin's DAC and the Bluetooth I2S. */
`default_nettype none

module lq_audio (
    input  wire        clk,
    input  wire        rst_n,
/* sound effects */
    input  wire        sfx_we,
    input  wire [15:0] sfx_data,
    output reg  [11:0] sfx_free,
/* the OPL2 port of LDoom's machine (not used: always "not full") */
    input  wire        opl_we,
    input  wire [8:0]  opl_data,
    output wire        opl_full,
/* the sound, signed */
    output reg  [15:0] mix
);

/* the DDS step at 66 MHz: 11025 Hz (x 2^32) */
localparam [31:0] SFX_STEP = 32'd717455;
/* the FIFO's size */
localparam [10:0] SFX_SIZE = 11'd512;

/* ---- the sample rate ---- */
reg  [31:0] dds_s;
reg         tick;
always @(posedge clk)
begin
/* the clock enable */
    {tick, dds_s} <= {1'b0, dds_s} + {1'b0, SFX_STEP};
end

/* ---- sound effects FIFO ---- */
reg  [15:0] sfx_mem [0:511];
reg  [8:0]  s_wp, s_rp;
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
        s_wp     <= 9'd0;
        s_rp     <= 9'd0;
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
            s_wp <= s_wp + 9'd1;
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
            s_rp <= s_rp + 9'd1;
        end
        s_cnt    <= s_cnt + ((sfx_we && (s_cnt != SFX_SIZE)) ? 11'd1 : 11'd0) - (s_pop ? 11'd1 : 11'd0);
        sfx_free <= {1'b0, SFX_SIZE} - {1'b0, s_cnt};
    end

/* ---- no music chip: the OPL port reads "not full" ---- */
assign opl_full = 1'b0;

/* ---- out ---- */
always @(posedge clk or negedge rst_n)
/* reset: silence */
    if (!rst_n)
    begin
        mix <= 16'd0;
    end
    else
    begin
        mix <= s_out;
    end

endmodule

`default_nettype wire
