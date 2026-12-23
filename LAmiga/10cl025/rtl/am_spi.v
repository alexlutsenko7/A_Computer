/* am_spi -- LAmiga: the ESP32's way into the Minimig core's SPI ports. */
/* */
/* On the MiST an ARM controller talks SPI to the core: floppy track data and the hard disk's */
/* task file (Paula, chip select 0), configuration, resets, memory writes such as the Kickstart */
/* (userio, chip select 1). Here the ESP32 does the same over its link: the link's flash stream */
/* frame (FLS, esp_link.v) sends every byte through the tape loader's flash pass-through port */
/* (register 0x40, fl_*), and the byte that came back arrives two frame bytes later. This module */
/* turns that port into the core's SPI bus; the machine word's bits [1:0] say which chip select */
/* the bytes go to (1 = Paula, 2 = userio, 0 = none; 3 = the core's direct SD select, unused). */
/* */
/* The pass-through port is SPI mode 0 (DCLK low at rest, MOSI set before the rising edge, MISO */
/* taken at the falling edge). The core's slaves are mode 3: SCK high at rest, data in at the */
/* rising edge, out at the falling edge, and the first bit is put out at the first falling edge */
/* after the chip select. So the core's clock is the inverted DCLK, half a clock later (a register */
/* on the falling edge), and MOSI one clock later, so it changes after the edge that takes it: */
/*   DCLK rises (t = H)  -> SCK falls at H + 1/2: the slave puts its bit out; */
/*   DCLK falls (t = 2H) -> the port takes MISO (the bit since H + 1/2); SCK rises at 2H + 1/2 and */
/*   the slave takes MOSI, which changes at 2H + 1. */
/* H = FL_HALF clocks of the loader (2 at 56 MHz: 36 ns per half bit, 0.57 us per byte, well within */
/* the link's 1 us per byte; the slave has 1.5 clocks = 27 ns to put its bit out). The slaves' SCK */
/* is a clock of its own, asynchronous to the core's 28 MHz, as the ARM's was. */
/* */
/* The two bytes at the end of a frame that only bring the last answers back must not reach the */
/* core: Paula takes a word out of a FIFO (the hard disk's sector buffer, the written floppy track) */
/* as soon as the first bit of a word is clocked, so they would take one word too many. The */
/* machine word's bits [28:16] give the frame's bytes for the core (0 = no limit): after that many */
/* bytes the core's clock stays high. The bits are counted at DCLK's falling edges (a bit is done */
/* there); the count is ready 1.5 clocks before the next rising edge would make SCK fall. */
`default_nettype none

module am_spi (
/* the tape loader's clock */
    input  wire       clk,
/* the pass-through port (tape_loader fl_*) */
    input  wire       fl_en,
    input  wire       fl_ncs,
    input  wire       fl_dclk,
    input  wire       fl_mosi,
    output wire       fl_miso,
/* the chip select the bytes go to (machine word [1:0]); the frame's bytes for the core (0 = all) */
    input  wire [1:0] sel,
    input  wire [12:0] limit,
/* the core's SPI bus */
    output reg  [2:0] m_scs = 3'b111,
    output reg        m_sck = 1'b1,
    output reg        m_sdi = 1'b0,
    input  wire       m_sdo
);

/* bits per byte */
localparam integer BYTE_SHIFT = 3;

/* the bits clocked in this frame, DCLK as it was */
reg  [15:0] bits = 16'd0;
reg         dclk_q = 1'b0;
/* the core still gets clock edges */
wire        clk_on = (limit == 13'd0) || (bits < ({3'd0, limit} << BYTE_SHIFT));

always @(negedge clk)
begin
/* the clock inverted, half a clock later; high while the port is not enabled or the limit is reached */
    m_sck <= !(fl_en & fl_dclk & clk_on);
end

always @(posedge clk)
begin
/* the bits of this frame, counted at DCLK's falling edges; a new frame starts at 0 */
    dclk_q <= fl_dclk;
    if (!fl_en || fl_ncs)
    begin
        bits <= 16'd0;
    end
    else if (dclk_q && !fl_dclk)
    begin
        bits <= bits + 16'd1;
    end
/* MOSI one clock later */
    m_sdi <= fl_mosi;
/* the chip select (active low) of the chosen slave, one clock later (the first SCK edge follows */
/* H clocks after the chip select) */
    m_scs[0] <= !(fl_en && !fl_ncs && (sel == 2'd1));
    m_scs[1] <= !(fl_en && !fl_ncs && (sel == 2'd2));
    m_scs[2] <= !(fl_en && !fl_ncs && (sel == 2'd3));
end

/* the slaves drive their data line low when they are not selected */
assign fl_miso = m_sdo;

endmodule

/* other files keep the default net type */
`default_nettype wire
