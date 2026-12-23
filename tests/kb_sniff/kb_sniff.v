/* kb_sniff -- records the bytes of the I/O board's keyboard module (CH9350L, 115200 8N1) */
/* into a 2048-byte block RAM that the PC reads over JTAG (In-System Memory Content Editor, */
/* instance "KBUF"). The first 2048 bytes after configuration are kept; then it stops. */
/* Used to learn the module's mouse frames (LAmiga). LED on = the buffer is full. */
`default_nettype none

module kb_sniff (
    input  wire CLOCK_50,
    input  wire KB_OUT,
    input  wire KB_IN,
    output wire LEDR
);

/* 50 MHz clocks per bit at 115200 baud, and half of it */
localparam integer BIT  = 434;
localparam integer HALF = 217;
/* bits of a byte, the stop bit's count */
localparam [3:0] DATA_BITS = 4'd8;
localparam [3:0] STOP_BIT = 4'd9;
/* the buffer's last address */
localparam [10:0] LAST = 11'd2047;

/* receiver: synchroniser, bit timer, bit counter, shift register */
reg  [2:0]  rx_s = 3'b111;
reg  [8:0]  tcnt = 9'd0;
reg  [3:0]  bcnt = 4'd0;
reg         busy = 1'b0;
reg  [7:0]  sh = 8'd0;
/* write port: address, data, enable; the buffer is full */
reg  [10:0] wa = 11'd0;
reg  [7:0]  wd = 8'd0;
reg         we = 1'b0;
reg         full = 1'b0;
/* the byte before; bytes of a status frame still to drop */
reg  [7:0]  prev = 8'd0;
reg  [1:0]  drop = 2'd0;
/* frame bytes */
localparam [7:0] HDR0 = 8'h57;
localparam [7:0] HDR1 = 8'hAB;
localparam [7:0] OP_STATUS = 8'h82;
/* the receive line: both module pins, as the machines do */
wire        rx = rx_s[2];

always @(posedge CLOCK_50)
begin
/* synchronise the line */
    rx_s <= {rx_s[1:0], KB_OUT & KB_IN};
    we   <= 1'b0;
    if (!busy)
    begin
/* a start bit: sample in the middle of the bits */
        if (!rx)
        begin
            busy <= 1'b1;
            tcnt <= HALF[8:0];
            bcnt <= 4'd0;
        end
    end
    else if (tcnt != 9'd0)
    begin
/* the time to the next sample */
        tcnt <= tcnt - 9'd1;
    end
    else
    begin
/* a sample: start bit, eight data bits (LSB first), stop bit */
        tcnt <= BIT[8:0] - 9'd1;
        bcnt <= bcnt + 4'd1;
        if ((bcnt != 4'd0) && (bcnt <= DATA_BITS))
        begin
            sh <= {rx, sh[7:1]};
        end
/* the stop bit: the byte is complete */
        if (bcnt == STOP_BIT)
        begin
            busy <= 1'b0;
            prev <= sh;
/* a status frame's opcode: its header (already written) is taken back, its last byte dropped */
            if ((prev == HDR1) && (sh == OP_STATUS) && (wa >= 11'd2) && !full)
            begin
                wa   <= wa - 11'd2;
                drop <= 2'd1;
            end
            else if (drop != 2'd0)
            begin
/* the status byte */
                drop <= drop - 2'd1;
            end
            else if (!full)
            begin
                wd <= sh;
                we <= 1'b1;
            end
        end
    end
/* the address after a write; full after the last */
    if (we)
    begin
        if (wa == LAST)
        begin
            full <= 1'b1;
        end
        wa <= wa + 11'd1;
    end
end

/* the buffer, readable over JTAG */
altsyncram #(
    .operation_mode         ("SINGLE_PORT"),
    .width_a                (8),
    .widthad_a              (11),
    .numwords_a             (2048),
    .outdata_reg_a          ("UNREGISTERED"),
    .lpm_hint               ("ENABLE_RUNTIME_MOD=YES,INSTANCE_NAME=KBUF"),
    .intended_device_family ("Cyclone 10 LP")
) u_buf (
    .clock0    (CLOCK_50),
    .address_a (wa),
    .data_a    (wd),
    .wren_a    (we),
    .q_a       ()
);

/* LED active low: on when the buffer is full */
assign LEDR = !full;

endmodule

/* other files keep the default net type */
`default_nettype wire
