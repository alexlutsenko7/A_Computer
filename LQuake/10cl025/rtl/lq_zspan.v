/* lq_zspan -- LQuake: Quake II's z-buffer spans (ref_soft D_DrawZSpans) in hardware */
/* */
/* Commands (through a FIFO, in the CPU's order): */
/* parameter writes  {2'b01, index, value}: P_STEP = izistep (16.16 per pixel), P_IZI = the next span's izi */
/*                   P_ZBASE = the z buffer's byte address, P_ZW = its width in z values */
/* spans             {2'b10, count (bits 41:32), byte address of the first z (bits 24:0)}, izi from P_IZI */
/* spans by place    {2'b11, count (bits 58:49), v (bits 48:41), u (bits 40:32), izi (bits 31:0)}: one command */
/*                   per span; the unit computes the address P_ZBASE + 2 * (v * P_ZW + u) (one clock more) */
/* The CPU computes izi = (int)(zi * 0x8000 * 0x10000) at the span's start, as the software does; the unit */
/* writes z = izi >> 16 for each pixel and steps izi. Two z values make a word (byte enables for a half word */
/* at either end), one z per clock. */
`default_nettype none

module lq_zspan #(
/* the command FIFO's depth (log 2) */
    parameter integer CQ_BITS = 1
) (
    input  wire        clk,
    input  wire        rst_n,
/* commands */
    input  wire        c_we,
    input  wire [63:0] c_data,
    output wire        c_full,
    output wire        busy,
/* word writes with byte enables (held until w_ready) */
    output reg         w_req,
    output reg  [24:2] w_addr,
    output reg  [31:0] w_data,
    output reg  [3:0]  w_be,
    input  wire        w_ready
);

/* command kinds */
localparam [1:0] K_PARAM = 2'b01;
localparam [1:0] K_SPAN = 2'b10;
localparam [1:0] K_PLACE = 2'b11;
/* parameters */
localparam [3:0] P_STEP = 4'd0;
localparam [3:0] P_IZI = 4'd1;
localparam [3:0] P_ZBASE = 4'd2;
localparam [3:0] P_ZW = 4'd3;

/* ---- the command FIFO ---- */
reg  [63:0] cq [0:(1<<CQ_BITS)-1];
reg  [CQ_BITS:0] cq_wp, cq_rp;
wire        cq_empty = (cq_wp == cq_rp);
wire [CQ_BITS:0] cq_used = cq_wp - cq_rp;
assign c_full = cq_used[CQ_BITS];
wire [63:0] cq_head = cq[cq_rp[CQ_BITS-1:0]];
always @(posedge clk)
begin
/* written */
    if (c_we && !c_full)
    begin
        cq[cq_wp[CQ_BITS-1:0]] <= c_data;
    end
end

/* ---- the span ---- */
reg  signed [31:0] step, izi;
reg  [24:1] za;
reg  [9:0]  zn;
reg         run;
/* the z buffer's place and width; a span by place: its v and u, the address being computed */
reg  [24:1] zbase;
reg  [9:0]  zw;
reg  [7:0]  pv;
reg  [8:0]  pu;
reg         calc;
/* the low half word waiting for its high half */
reg         lo_v;
reg  [15:0] lo_d;
wire        wait_w = w_req && !w_ready;

always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
        cq_wp <= {(CQ_BITS+1){1'b0}};
        cq_rp <= {(CQ_BITS+1){1'b0}};
        run   <= 1'b0;
        calc  <= 1'b0;
        lo_v  <= 1'b0;
        w_req <= 1'b0;
        step  <= 32'sd0;
        izi   <= 32'sd0;
    end
    else
    begin
/* the FIFO's write pointer; a word taken */
        if (c_we && !c_full)
        begin
            cq_wp <= cq_wp + 1'b1;
        end
        if (w_req && w_ready)
        begin
            w_req <= 1'b0;
        end
        if (calc)
        begin
/* a span by place: its address (the multiplier's product registered here), then its z values */
            calc <= 1'b0;
            za   <= zbase + ({16'd0, pv} * {14'd0, zw}) + {15'd0, pu};
            run  <= 1'b1;
        end
        else if (!run && !cq_empty)
        begin
/* the next command */
            cq_rp <= cq_rp + 1'b1;
            if ((cq_head[63:62] == K_PARAM) && (cq_head[35:32] == P_ZBASE))
            begin
                zbase <= cq_head[24:1];
            end
            if ((cq_head[63:62] == K_PARAM) && (cq_head[35:32] == P_ZW))
            begin
                zw <= cq_head[9:0];
            end
            if ((cq_head[63:62] == K_PLACE) && (cq_head[58:49] != 10'd0))
            begin
                izi  <= cq_head[31:0];
                pv   <= cq_head[48:41];
                pu   <= cq_head[40:32];
                zn   <= cq_head[58:49];
                calc <= 1'b1;
            end
            if ((cq_head[63:62] == K_PARAM) && (cq_head[35:32] == P_STEP))
            begin
                step <= cq_head[31:0];
            end
            if ((cq_head[63:62] == K_PARAM) && (cq_head[35:32] == P_IZI))
            begin
                izi <= cq_head[31:0];
            end
            if ((cq_head[63:62] == K_SPAN) && (cq_head[41:32] != 10'd0))
            begin
                za  <= cq_head[24:1];
                zn  <= cq_head[41:32];
                run <= 1'b1;
            end
        end
        else if (run && !wait_w)
        begin
/* a z value: the low half waits (unless it is the span's last), the high half completes the word */
            izi <= izi + step;
            za  <= za + 24'd1;
            zn  <= zn - 10'd1;
            if (zn == 10'd1)
            begin
                run <= 1'b0;
            end
            if (!za[1])
            begin
                lo_v <= (zn != 10'd1);
                lo_d <= izi[31:16];
                if (zn == 10'd1)
                begin
                    w_req  <= 1'b1;
                    w_addr <= za[24:2];
                    w_data <= {16'd0, izi[31:16]};
                    w_be   <= 4'b0011;
                end
            end
            else
            begin
                lo_v   <= 1'b0;
                w_req  <= 1'b1;
                w_addr <= za[24:2];
                w_data <= {izi[31:16], lo_d};
                w_be   <= lo_v ? 4'b1111 : 4'b1100;
            end
        end
    end

/* idle: nothing queued, written or waiting */
assign busy = !cq_empty || run || calc || w_req;

endmodule

`default_nettype wire
