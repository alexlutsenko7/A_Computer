/* am_keyboard -- LAmiga: USB keyboard and mouse through the I/O board's CH9350L module */
/* (115200 8N1) -> key events and mouse movements for the Minimig core, loader keys for the ESP32 */
/* */
/* The module (state 0, alone) sends frames 57 AB 88 <len> <id> <data ...> <seq> <sum>: len counts */
/* id, data, seq and sum; id bits [5:4] = 01 keyboard, 10 mouse; bits [2:1] = 10 boot protocol; */
/* sum = data + seq (8 bits). Its status frames (57 AB 82 Ax) and others are skipped. Frames of */
/* states 2..4 (57 AB 01 <8 bytes keyboard>, 57 AB 02 <4 bytes mouse>) are taken too. */
/* The frame's length is followed, so data bytes that look like a header do not break it. */
/* */
/* Keyboard: a report = modifier byte, reserved byte, six key codes. Every change between two */
/* reports becomes one Amiga key event (raw code, bit 7 = released): the modifiers, then the keys */
/* released, then the keys pressed; USB codes are looked up in am_keymap.hex (tools/mk_keymap.py; */
/* FF = no Amiga key). Caps Lock is a lock as on the Amiga: one press = down, the next = up. While */
/* the OSD has the keyboard (block) the Amiga gets an empty report (all keys released). The core's */
/* keyboard path (amiga_keyboard.v, CIA-A) takes one key at a time, so the events leave a FIFO */
/* KEY_GAP apart, like a real keyboard's bytes. */
/* */
/* Mouse: buttons, X, Y (and wheel, unused) as the boot protocol has them; longer reports with */
/* 16-bit movements and a report ID are recognised by their length (see the mouse section). */
/* mraw = {id, data bytes, first two data bytes} of the last mouse frame (for the ESP32's console). */
/* */
/* Pad mouse: Insert switches the joystick of port 1 (pad 2 / DB9-2, pad_dir and pad_btn) between */
/* joystick and mouse (pad_mouse = 1: the top level keeps it away from the joystick port). As a */
/* mouse its directions move the pointer every PAD_TICK, 1 count at first and faster while held */
/* (up to PAD_SPEED_MAX); B = left button, C = right button. Not while the OSD is open. */
/* */
/* To the core (MiST's user_io interface): km_type 0 = X movement, 1 = Y movement (counted on */
/* km_strobe), 2 = key code (taken when km_level toggles); the type and data stay for KM_HOLD */
/* clocks after each event. Ctrl + left Amiga + right Amiga (Windows keys, or Menu for the right */
/* one) = amiga_rst, the Amiga's keyboard reset. */
/* */
/* lkeys (bit meanings as the other machines, read by the ESP32 firmware): */
/* 0 F12   1 keypad 8 / Up   2 keypad 2 / Down   3 keypad 4 / Left   4 keypad 6 / Right */
/* 5 keypad Enter / Enter   9 Esc / Backspace   16 F11 (Bluetooth menu);   the others are 0 here. */
/* cad = Ctrl + Alt + Del, seen = a frame arrived, raw = {modifiers, key 1, key 2, key 3}. */
`default_nettype none

module am_keyboard #(
    parameter integer CLK_HZ     = 28333333,
    parameter integer BAUD       = 115200,
    parameter         KEYMAP_HEX = "am_keymap.hex"
)(
    input  wire        clk,
    input  wire        rst_n,
/* asynchronous */
    input  wire        rx,
/* asynchronous: the OSD has the keyboard */
    input  wire        block,
/* port 1's joystick, active high, levels in this clock: {up, down, left, right}, {C, B} */
    input  wire [3:0]  pad_dir,
    input  wire [1:0]  pad_btn,

/* to the Minimig core */
    output reg  [1:0]  km_type,
    output reg  [7:0]  km_data,
    output reg         km_strobe,
    output reg         km_level,
    output reg  [2:0]  mouse_btn,
    output reg         amiga_rst,
/* port 1's joystick is the mouse */
    output reg         pad_mouse,

/* to the tape loader / ESP32 */
    output reg  [17:0] lkeys,
    output reg         cad,
    output reg         seen,
    output reg  [31:0] raw,
    output reg  [31:0] mraw
);

/* ---- constants ---- */
/* clocks per bit and half a bit */
localparam integer BIT  = CLK_HZ / BAUD;
localparam integer HALF = BIT / 2;
/* the UART's bit count of a byte's stop bit, the data bits */
localparam [3:0] STOP_BIT = 4'd9;
localparam [3:0] DATA_BITS = 4'd8;
/* frame bytes */
localparam [7:0] HDR0 = 8'h57;
localparam [7:0] HDR1 = 8'hAB;
localparam [7:0] OP_DATA0 = 8'h88;
localparam [7:0] OP_DATA1 = 8'h83;
localparam [7:0] OP_KBD = 8'h01;
localparam [7:0] OP_MOUSE = 8'h02;
/* the length byte's limits (id + data + seq + sum), the bytes after the data */
localparam [7:0] LEN_MIN = 8'd4;
localparam [7:0] LEN_MAX = 8'd72;
localparam [7:0] LEN_EXTRA = 8'd3;
/* data bytes of the state 2 frames */
localparam [7:0] N_KBD = 8'd8;
localparam [7:0] N_MOUSE = 8'd4;
/* bytes kept of a frame's data */
localparam integer BUF_N = 8;
/* the id byte: device kind field (bits 5:4), protocol field (bits 2:1) */
localparam [1:0] KIND_KBD = 2'b01;
localparam [1:0] KIND_MOUSE = 2'b10;
localparam [1:0] PROTO_BOOT = 2'b10;
/* parser states */
localparam [2:0] P_IDLE = 3'd0, P_H1 = 3'd1, P_OP = 3'd2, P_LEN = 3'd3, P_ID = 3'd4, P_DATA = 3'd5, P_TAIL = 3'd6;
/* USB key codes: the first real key (0..3 = none / errors), board keys and special keys */
localparam [7:0] KEY_FIRST = 8'h04;
localparam [7:0] KEY_F11 = 8'h44;
localparam [7:0] KEY_F12 = 8'h45;
localparam [7:0] KEY_ESC = 8'h29;
localparam [7:0] KEY_BACKSPACE = 8'h2A;
localparam [7:0] KEY_ENTER = 8'h28;
localparam [7:0] KEY_KP_ENTER = 8'h58;
localparam [7:0] KEY_RIGHT = 8'h4F;
localparam [7:0] KEY_LEFT = 8'h50;
localparam [7:0] KEY_DOWN = 8'h51;
localparam [7:0] KEY_UP = 8'h52;
localparam [7:0] KEY_KP2 = 8'h5A;
localparam [7:0] KEY_KP4 = 8'h5C;
localparam [7:0] KEY_KP6 = 8'h5E;
localparam [7:0] KEY_KP8 = 8'h60;
localparam [7:0] KEY_DELETE = 8'h4C;
localparam [7:0] KEY_MENU = 8'h65;
localparam [7:0] KEY_CAPS = 8'h39;
/* the table's "no Amiga key" */
localparam [7:0] NO_KEY = 8'hFF;
/* the pad mouse: its key (no Amiga key), a movement step every 10 ms, the speed: 1 count per step */
/* at first, one more every 2^PAD_RAMP_SHIFT steps held, at most PAD_SPEED_MAX */
localparam [7:0] KEY_INSERT = 8'h49;
localparam integer PAD_STEPS_PER_S = 100;
localparam integer PAD_TICK = CLK_HZ / PAD_STEPS_PER_S;
localparam integer PAD_RAMP_SHIFT = 4;
localparam [3:0] PAD_SPEED_MAX = 4'd6;
localparam [7:0] PAD_HELD_MAX = (PAD_SPEED_MAX - 4'd1) << PAD_RAMP_SHIFT;
localparam integer PD_UP = 3, PD_DOWN = 2, PD_LEFT = 1, PD_RIGHT = 0;
localparam integer PB_C = 1, PB_B = 0;
/* Amiga codes: Caps Lock, and the modifiers in the order of the USB modifier byte's bits */
/* (left Ctrl, Shift, Alt, GUI, right Ctrl, Shift, Alt, GUI) */
localparam [6:0] AM_CAPS = 7'h62;
localparam [6:0] AM_CTRL = 7'h63;
localparam [6:0] AM_LSHIFT = 7'h60;
localparam [6:0] AM_LALT = 7'h64;
localparam [6:0] AM_LAMIGA = 7'h66;
localparam [6:0] AM_RSHIFT = 7'h61;
localparam [6:0] AM_RALT = 7'h65;
localparam [6:0] AM_RAMIGA = 7'h67;
/* modifier byte bits */
localparam integer M_LCTRL = 0, M_LALT = 2, M_LGUI = 3, M_RCTRL = 4, M_RALT = 6, M_RGUI = 7;
/* diff states */
localparam [2:0] D_IDLE = 3'd0, D_MODS = 3'd1, D_OLD = 3'd2, D_NEW = 3'd3, D_END = 3'd4;
/* the last modifier bit, the last key index */
localparam [2:0] MOD_LAST = 3'd7;
localparam [2:0] KEY_LAST = 3'd5;
/* key FIFO: entries (address bits), and the time between two keys (2 ms) */
localparam integer FIFO_AW = 4;
localparam integer KEY_GAP = CLK_HZ / 500;
/* clocks the type and data stay after an event (the core looks at them on its 7 MHz enables) */
localparam [4:0] KM_HOLD = 5'd16;
/* the core's event types */
localparam [1:0] T_X = 2'd0, T_Y = 2'd1, T_KEY = 2'd2;
/* mouse report lengths: up to this many data bytes = 8-bit boot format; the 16-bit formats */
localparam [7:0] MS_SHORT = 8'd5;
localparam [7:0] MS_WIDE = 8'd6;
/* 8-bit movement limits */
localparam signed [15:0] MV_MAX = 16'sd127;
localparam signed [15:0] MV_MIN = -16'sd127;
/* the accumulated movement's limits (8 bits signed) */
localparam signed [9:0] ACC_MAX = 10'sd127;
localparam signed [9:0] ACC_MIN = -10'sd127;

/* ---- declarations ---- */
/* UART: synchroniser, bit timer, bit count, shift register, the byte and its strobe */
reg  [2:0]  rx_s;
reg  [11:0] tcnt;
reg  [3:0]  bcnt;
reg         rbusy;
reg  [7:0]  sh;
reg  [7:0]  rx_byte;
reg         byte_ok;
/* parser: state, bytes left of the data, bytes taken, the id byte, the sum, the frame is a */
/* checked one (state 0 / 1) */
reg  [2:0]  pst;
reg  [7:0]  left;
reg  [7:0]  n_data;
reg  [7:0]  fid;
reg  [7:0]  fsum;
reg         fchk;
/* the frame's first bytes */
reg  [7:0]  fbuf [0:BUF_N-1];
/* a whole frame arrived: keyboard, mouse */
reg         kbd_done;
reg         ms_done;
/* keyboard: the report as received, what the Amiga was told, what it should be told */
reg  [7:0]  r_mods;
reg  [7:0]  r_k [0:5];
reg  [7:0]  cur_mods;
reg  [7:0]  cur_k [0:5];
reg  [7:0]  new_mods;
reg  [7:0]  new_k [0:5];
/* the OSD state, synchronised; the report is to be compared again */
reg  [1:0]  block_s;
reg         block_q;
reg         redo;
/* diff: state, index, the lookup's phase (address, table, result), the key looked at and its */
/* direction, it is to be sent */
reg  [2:0]  dst;
reg  [2:0]  di;
reg  [1:0]  dph;
reg  [7:0]  dkey;
reg         dup;
reg         dwant;
/* Caps Lock's state */
reg         caps;
/* the key table and its output */
reg  [7:0]  keymap [0:255];
reg  [7:0]  map_q;
/* key FIFO */
reg  [7:0]  fifo [0:(1 << FIFO_AW) - 1];
reg  [FIFO_AW-1:0] f_wr;
reg  [FIFO_AW-1:0] f_rd;
reg  [FIFO_AW:0]   f_cnt;
reg         push;
reg  [7:0]  push_d;
/* output: hold time, time to the next key, the mouse's second event is due */
reg  [4:0]  hold;
reg  [16:0] gap;
reg         y_due;
/* mouse: movement collected, buttons, a movement is waiting */
reg  signed [9:0] ms_dx;
reg  signed [9:0] ms_dy;
reg         ms_pend;
/* the mouse report's movement as read (16 bits) and limited (8 bits) */
reg  signed [15:0] mx;
reg  signed [15:0] my;
reg  [2:0]  mb;
reg  signed [7:0]  mx8;
reg  signed [7:0]  my8;
/* the pad mouse: Insert as it was, step timer, a step now, steps held, the USB mouse's buttons */
reg         ins_q;
reg  [19:0] pad_cnt;
reg         p_tick;
reg  [7:0]  pad_held;
reg  [2:0]  usb_mb;
/* loop index */
integer     i;

/* the key table */
initial
begin
    $readmemh(KEYMAP_HEX, keymap);
end

/* is a key in a report? */
function in_set;
    input [7:0] key;
    input [47:0] set;
begin
    in_set = (key == set[7:0]) || (key == set[15:8]) || (key == set[23:16]) || (key == set[31:24]) ||
             (key == set[39:32]) || (key == set[47:40]);
end
endfunction

/* the received report's keys as one word, for in_set and the loader keys */
wire [47:0] r_set = {r_k[5], r_k[4], r_k[3], r_k[2], r_k[1], r_k[0]};
wire [47:0] cur_set = {cur_k[5], cur_k[4], cur_k[3], cur_k[2], cur_k[1], cur_k[0]};
wire [47:0] new_set = {new_k[5], new_k[4], new_k[3], new_k[2], new_k[1], new_k[0]};
/* a modifier's Amiga code */
reg  [6:0]  mod_code;
always @(*)
begin
    case (di)
        3'd0: mod_code = AM_CTRL;
        3'd1: mod_code = AM_LSHIFT;
        3'd2: mod_code = AM_LALT;
        3'd3: mod_code = AM_LAMIGA;
        3'd4: mod_code = AM_CTRL;
        3'd5: mod_code = AM_RSHIFT;
        3'd6: mod_code = AM_RALT;
        default: mod_code = AM_RAMIGA;
    endcase
end

/* ---- UART receiver ---- */
always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
/* idle line */
        rx_s    <= 3'b111;
        tcnt    <= 12'd0;
        bcnt    <= 4'd0;
        rbusy   <= 1'b0;
        sh      <= 8'd0;
        rx_byte <= 8'd0;
        byte_ok <= 1'b0;
    end
    else
    begin
/* synchronise; a byte is there for one clock */
        rx_s    <= {rx_s[1:0], rx};
        byte_ok <= 1'b0;
        if (!rbusy)
        begin
/* a start bit: the bits are sampled in their middle */
            if (!rx_s[2])
            begin
                rbusy <= 1'b1;
                tcnt  <= HALF[11:0];
                bcnt  <= 4'd0;
            end
        end
        else if (tcnt != 12'd0)
        begin
/* to the next sample */
            tcnt <= tcnt - 12'd1;
        end
        else
        begin
/* a sample: start bit (checked), eight data bits LSB first, stop bit */
            tcnt <= BIT[11:0] - 12'd1;
            bcnt <= bcnt + 4'd1;
            if ((bcnt == 4'd0) && rx_s[2])
            begin
/* a glitch, no start bit */
                rbusy <= 1'b0;
            end
            if ((bcnt != 4'd0) && (bcnt <= DATA_BITS))
            begin
                sh <= {rx_s[2], sh[7:1]};
            end
/* the stop bit: the byte is complete */
            if (bcnt == STOP_BIT)
            begin
                rbusy   <= 1'b0;
                rx_byte <= sh;
                byte_ok <= 1'b1;
            end
        end
    end

/* ---- frame parser ---- */
always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
/* waiting for a header */
        pst      <= P_IDLE;
        left     <= 8'd0;
        n_data   <= 8'd0;
        fid      <= 8'd0;
        fsum     <= 8'd0;
        fchk     <= 1'b0;
        kbd_done <= 1'b0;
        ms_done  <= 1'b0;
        seen     <= 1'b0;
        for (i = 0; i < BUF_N; i = i + 1)
        begin
            fbuf[i] <= 8'd0;
        end
    end
    else
    begin
/* a frame is complete for one clock */
        kbd_done <= 1'b0;
        ms_done  <= 1'b0;
        if (byte_ok)
        begin
            case (pst)
/* the header's first byte */
                P_IDLE:
                    if (rx_byte == HDR0)
                    begin
                        pst <= P_H1;
                    end
/* its second byte */
                P_H1:
                    if (rx_byte == HDR1)
                    begin
                        pst <= P_OP;
                    end
                    else if (rx_byte != HDR0)
                    begin
                        pst <= P_IDLE;
                    end
/* the opcode: a data frame with a length, or a state 2 frame of fixed length */
                P_OP:
                begin
                    n_data <= 8'd0;
                    fsum   <= 8'd0;
                    if ((rx_byte == OP_DATA0) || (rx_byte == OP_DATA1))
                    begin
                        pst  <= P_LEN;
                        fchk <= 1'b1;
                    end
/* state 2: keyboard or mouse data follow at once */
                    else if (rx_byte == OP_KBD)
                    begin
                        pst  <= P_DATA;
                        fchk <= 1'b0;
                        fid  <= {2'b00, KIND_KBD, 1'b0, PROTO_BOOT, 1'b0};
                        left <= N_KBD;
                    end
                    else if (rx_byte == OP_MOUSE)
                    begin
                        pst  <= P_DATA;
                        fchk <= 1'b0;
                        fid  <= {2'b00, KIND_MOUSE, 1'b0, PROTO_BOOT, 1'b0};
                        left <= N_MOUSE;
                    end
                    else
                    begin
/* a status or command frame: not ours */
                        pst <= P_IDLE;
                    end
                end
/* the length: id + data + seq + sum */
                P_LEN:
                    if ((rx_byte < LEN_MIN) || (rx_byte > LEN_MAX))
                    begin
                        pst <= P_IDLE;
                    end
                    else
                    begin
                        pst  <= P_ID;
                        left <= rx_byte - LEN_EXTRA;
                    end
/* the id byte */
                P_ID:
                begin
                    fid <= rx_byte;
                    pst <= P_DATA;
                end
/* the data bytes (the first BUF_N are kept) */
                P_DATA:
                begin
                    if (n_data < BUF_N)
                    begin
                        fbuf[n_data[2:0]] <= rx_byte;
                    end
                    n_data <= n_data + 8'd1;
                    fsum   <= fsum + rx_byte;
                    left   <= left - 8'd1;
/* the last data byte: seq and sum follow (state 0 / 1), or the frame is complete */
                    if (left == 8'd1)
                    begin
                        if (fchk)
                        begin
                            pst  <= P_TAIL;
                            left <= 8'd2;
                        end
                        else
                        begin
                            pst      <= P_IDLE;
                            seen     <= 1'b1;
                            kbd_done <= fid[5:4] == KIND_KBD;
                            ms_done  <= fid[5:4] == KIND_MOUSE;
                        end
                    end
                end
/* seq (counted in the sum), then the sum itself */
                P_TAIL:
                begin
                    left <= left - 8'd1;
                    if (left == 8'd2)
                    begin
                        fsum <= fsum + rx_byte;
                    end
                    else
                    begin
                        pst <= P_IDLE;
/* a good frame */
                        if (fsum == rx_byte)
                        begin
                            seen     <= 1'b1;
                            kbd_done <= fid[5:4] == KIND_KBD;
                            ms_done  <= fid[5:4] == KIND_MOUSE;
                        end
                    end
                end
                default: pst <= P_IDLE;
            endcase
        end
    end

/* ---- keyboard report: kept, loader keys ---- */
/* the report's bytes past the data received count as 0 */
always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
/* no keys */
        r_mods    <= 8'd0;
        lkeys     <= 18'd0;
        cad       <= 1'b0;
        raw       <= 32'd0;
        amiga_rst <= 1'b0;
        for (i = 0; i < 6; i = i + 1)
        begin
            r_k[i] <= 8'd0;
        end
    end
    else if (kbd_done)
    begin
/* modifiers in byte 0, the keys in bytes 2..7 */
        r_mods <= fbuf[0];
        for (i = 0; i < 6; i = i + 1)
        begin
            r_k[i] <= (n_data > (i + 2)) ? fbuf[i + 2] : 8'd0;
        end
    end
    else
    begin
/* 17 F11 (Bluetooth menu) at bit 16 */
        lkeys <= {1'b0, in_set(KEY_F11, r_set), 6'd0,
/* 9 Esc / Backspace */
                  in_set(KEY_ESC, r_set) | in_set(KEY_BACKSPACE, r_set), 3'd0,
/* 5 Enter */
                  in_set(KEY_KP_ENTER, r_set) | in_set(KEY_ENTER, r_set),
/* 4 Right, 3 Left */
                  in_set(KEY_KP6, r_set) | in_set(KEY_RIGHT, r_set),
                  in_set(KEY_KP4, r_set) | in_set(KEY_LEFT, r_set),
/* 2 Down, 1 Up */
                  in_set(KEY_KP2, r_set) | in_set(KEY_DOWN, r_set),
                  in_set(KEY_KP8, r_set) | in_set(KEY_UP, r_set),
/* 0 F12 */
                  in_set(KEY_F12, r_set)};
/* Ctrl + Alt + Del */
        cad <= in_set(KEY_DELETE, r_set) && (r_mods[M_LCTRL] | r_mods[M_RCTRL]) && (r_mods[M_LALT] | r_mods[M_RALT]);
/* Ctrl + left Amiga + right Amiga (or Menu) */
        amiga_rst <= (r_mods[M_LCTRL] | r_mods[M_RCTRL]) && r_mods[M_LGUI] && (r_mods[M_RGUI] | in_set(KEY_MENU, r_set));
/* the raw report for the ESP32 */
        raw <= {r_mods, r_k[0], r_k[1], r_k[2]};
    end

/* ---- key events: diff of what the Amiga was told against the report ---- */
always @(posedge clk)
/* the table, read one clock after its address */
    map_q <= keymap[dkey];

always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
/* nothing held */
        block_s  <= 2'b00;
        block_q  <= 1'b0;
        redo     <= 1'b0;
        dst      <= D_IDLE;
        di       <= 3'd0;
        dph      <= 2'd0;
        dkey     <= 8'd0;
        dup      <= 1'b0;
        dwant    <= 1'b0;
        caps     <= 1'b0;
        cur_mods <= 8'd0;
        new_mods <= 8'd0;
        push     <= 1'b0;
        push_d   <= 8'd0;
        for (i = 0; i < 6; i = i + 1)
        begin
            cur_k[i] <= 8'd0;
            new_k[i] <= 8'd0;
        end
    end
    else
    begin
/* the OSD state; a report or a change of it means compare again */
        block_s <= {block_s[0], block};
        push    <= 1'b0;
        if (kbd_done || (block_s[1] != block_q))
        begin
            redo <= 1'b1;
        end
        case (dst)
/* start: what the Amiga should be told (nothing while the OSD has the keyboard) */
            D_IDLE:
                if (redo)
                begin
                    redo     <= 1'b0;
                    block_q  <= block_s[1];
                    new_mods <= block_s[1] ? 8'd0 : r_mods;
                    for (i = 0; i < 6; i = i + 1)
                    begin
                        new_k[i] <= block_s[1] ? 8'd0 : r_k[i];
                    end
                    dst <= D_MODS;
                    di  <= 3'd0;
                    dph <= 2'd0;
                end
/* the modifiers, one per clock */
            D_MODS:
            begin
                if (cur_mods[di] != new_mods[di])
                begin
                    push   <= 1'b1;
                    push_d <= {!new_mods[di], mod_code};
                end
                di <= di + 3'd1;
                if (di == MOD_LAST)
                begin
                    dst <= D_OLD;
                    di  <= 3'd0;
                end
            end
/* the keys released, then the keys pressed: phase 0 gives the table the key, phase 1 waits */
/* for the table's register, phase 2 sends the key */
            D_OLD, D_NEW:
                if (dph == 2'd0)
                begin
                    dph  <= 2'd1;
                    dkey <= (dst == D_OLD) ? cur_k[di] : new_k[di];
                    dup  <= dst == D_OLD;
/* a real key that is not in the other report */
                    if (dst == D_OLD)
                    begin
                        dwant <= (cur_k[di] >= KEY_FIRST) && !in_set(cur_k[di], new_set);
                    end
                    else
                    begin
                        dwant <= (new_k[di] >= KEY_FIRST) && !in_set(new_k[di], cur_set);
                    end
                end
                else if (dph == 2'd1)
                begin
                    dph <= 2'd2;
                end
                else
                begin
                    dph <= 2'd0;
/* Caps Lock: a press changes the lock, a release does nothing */
                    if (dwant && (dkey == KEY_CAPS))
                    begin
                        if (!dup)
                        begin
                            caps   <= !caps;
                            push   <= 1'b1;
                            push_d <= {caps, AM_CAPS};
                        end
                    end
                    else if (dwant && (map_q != NO_KEY))
                    begin
/* an Amiga key */
                        push   <= 1'b1;
                        push_d <= {dup, map_q[6:0]};
                    end
/* the next key, then the next pass */
                    di <= di + 3'd1;
                    if (di == KEY_LAST)
                    begin
                        di  <= 3'd0;
                        dst <= (dst == D_OLD) ? D_NEW : D_END;
                    end
                end
/* the Amiga knows now */
            D_END:
            begin
                cur_mods <= new_mods;
                for (i = 0; i < 6; i = i + 1)
                begin
                    cur_k[i] <= new_k[i];
                end
                dst <= D_IDLE;
            end
            default: dst <= D_IDLE;
        endcase
    end

/* ---- mouse report -> movement ---- */
/* 3..5 data bytes: buttons, X, Y (, wheel, pan), 8 bits each (boot protocol); 6 bytes: buttons, */
/* X and Y of 16 bits, wheel; 7 or more: report ID, buttons, X and Y of 16 bits, ... */
always @(*)
begin
    if (n_data < MS_SHORT + 8'd1)
    begin
        mb = fbuf[0][2:0];
        mx = {{8{fbuf[1][7]}}, fbuf[1]};
        my = {{8{fbuf[2][7]}}, fbuf[2]};
    end
    else if (n_data == MS_WIDE)
    begin
/* 16-bit movements */
        mb = fbuf[0][2:0];
        mx = {fbuf[2], fbuf[1]};
        my = {fbuf[4], fbuf[3]};
    end
    else
    begin
/* a report ID first */
        mb = fbuf[1][2:0];
        mx = {fbuf[3], fbuf[2]};
        my = {fbuf[5], fbuf[4]};
    end
/* limited to 8 bits */
    mx8 = (mx > MV_MAX) ? MV_MAX[7:0] : ((mx < MV_MIN) ? MV_MIN[7:0] : mx[7:0]);
    my8 = (my > MV_MAX) ? MV_MAX[7:0] : ((my < MV_MIN) ? MV_MIN[7:0] : my[7:0]);
end

/* ---- the pad mouse ---- */
/* on, and not while the OSD has the keys and joysticks */
wire        pad_on = pad_mouse && !block_s[1];
/* this step's speed and movement (Y counts down the screen, as the USB mouse's) */
wire [3:0]  pad_spd = 4'd1 + pad_held[7:PAD_RAMP_SHIFT];
wire signed [9:0] pdx = pad_dir[PD_RIGHT] ? $signed({6'd0, pad_spd}) :
                        (pad_dir[PD_LEFT] ? -$signed({6'd0, pad_spd}) : 10'sd0);
wire signed [9:0] pdy = pad_dir[PD_DOWN] ? $signed({6'd0, pad_spd}) :
                        (pad_dir[PD_UP] ? -$signed({6'd0, pad_spd}) : 10'sd0);
/* a step with a direction held */
wire        p_move = p_tick && pad_on && (pad_dir != 4'd0);

always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
/* a joystick, the timer at its start */
        pad_mouse <= 1'b0;
        ins_q     <= 1'b0;
        pad_cnt   <= 20'd0;
        p_tick    <= 1'b0;
        pad_held  <= 8'd0;
    end
    else
    begin
/* Insert pressed (not in the OSD): joystick <-> mouse */
        ins_q <= in_set(KEY_INSERT, r_set);
        if (in_set(KEY_INSERT, r_set) && !ins_q && !block_s[1])
        begin
            pad_mouse <= !pad_mouse;
        end
/* the step timer */
        p_tick <= 1'b0;
        if (pad_cnt == 20'd0)
        begin
            pad_cnt <= PAD_TICK - 1;
            p_tick  <= 1'b1;
        end
        else
        begin
            pad_cnt <= pad_cnt - 20'd1;
        end
/* how long a direction is held: the speed grows with it */
        if (p_tick)
        begin
            if (pad_on && (pad_dir != 4'd0))
            begin
                if (pad_held != PAD_HELD_MAX)
                begin
                    pad_held <= pad_held + 8'd1;
                end
            end
            else
            begin
                pad_held <= 8'd0;
            end
        end
    end

/* ---- the key FIFO and the events to the core ---- */
/* a key goes into the FIFO (not when it is full); the next key goes out (one per KEY_GAP, not */
/* while an event's type and data are held or the mouse's Y is due) */
wire        f_in  = push && (f_cnt != (1 << FIFO_AW));
wire        f_out = (hold == 5'd0) && !y_due && (f_cnt != 0) && (gap == 17'd0);
/* the mouse's X goes out when nothing else does */
wire        x_out = (hold == 5'd0) && !y_due && !f_out && ms_pend && !ms_done;
/* the collected movement: cleared when it is sent, plus a new report's, limited */
wire signed [9:0] dx_base = x_out ? 10'sd0 : ms_dx;
wire signed [9:0] dy_base = y_due ? 10'sd0 : ms_dy;
wire signed [9:0] dx_sum = dx_base + (ms_done ? {{2{mx8[7]}}, mx8} : 10'sd0) + (p_move ? pdx : 10'sd0);
wire signed [9:0] dy_sum = dy_base + (ms_done ? {{2{my8[7]}}, my8} : 10'sd0) + (p_move ? pdy : 10'sd0);

always @(posedge clk or negedge rst_n)
    if (!rst_n)
    begin
/* empty, no event */
        f_wr      <= {FIFO_AW{1'b0}};
        f_rd      <= {FIFO_AW{1'b0}};
        f_cnt     <= {(FIFO_AW + 1){1'b0}};
        hold      <= 5'd0;
        gap       <= 17'd0;
        y_due     <= 1'b0;
        km_type   <= T_KEY;
        km_data   <= 8'd0;
        km_strobe <= 1'b0;
        km_level  <= 1'b0;
        mouse_btn <= 3'd0;
        usb_mb    <= 3'd0;
        ms_dx     <= 10'sd0;
        ms_dy     <= 10'sd0;
        ms_pend   <= 1'b0;
        mraw      <= 32'd0;
    end
    else
    begin
        km_strobe <= 1'b0;
/* a key into the FIFO */
        if (f_in)
        begin
            fifo[f_wr] <= push_d;
            f_wr       <= f_wr + 1'b1;
        end
/* the FIFO's fill: in and out in the same clock cancel */
        if (f_in && !f_out)
        begin
            f_cnt <= f_cnt + 1'b1;
        end
        else if (f_out && !f_in)
        begin
            f_cnt <= f_cnt - 1'b1;
        end
/* the movement collected, limited to 8 bits */
        ms_dx <= (dx_sum > ACC_MAX) ? ACC_MAX : ((dx_sum < ACC_MIN) ? ACC_MIN : dx_sum);
        ms_dy <= (dy_sum > ACC_MAX) ? ACC_MAX : ((dy_sum < ACC_MIN) ? ACC_MIN : dy_sum);
/* a mouse report: buttons at once, the movement waits to be sent; a pad mouse step likewise */
        if (ms_done || p_move)
        begin
            ms_pend <= 1'b1;
            if (ms_done)
            begin
                usb_mb <= mb;
                mraw   <= {fid, n_data, fbuf[0], fbuf[1]};
            end
        end
        else if (x_out)
        begin
            ms_pend <= 1'b0;
        end
/* the buttons: the USB mouse's and the pad mouse's B (left) and C (right) */
        mouse_btn <= (ms_done ? mb : usb_mb) | (pad_on ? {1'b0, pad_btn[PB_C], pad_btn[PB_B]} : 3'd0);
/* the time to the next key */
        if (gap != 17'd0)
        begin
            gap <= gap - 17'd1;
        end
/* the events: the mouse's Y, the next key, the mouse's X */
        if (y_due)
        begin
            y_due     <= 1'b0;
            km_type   <= T_Y;
            km_data   <= ms_dy[7:0];
            km_strobe <= 1'b1;
            hold      <= KM_HOLD;
        end
        else if (hold != 5'd0)
        begin
/* the last event's type and data stay */
            hold <= hold - 5'd1;
        end
        else if (f_out)
        begin
/* a key: the level toggles */
            km_type  <= T_KEY;
            km_data  <= fifo[f_rd];
            km_level <= !km_level;
            f_rd     <= f_rd + 1'b1;
            hold     <= KM_HOLD;
            gap      <= KEY_GAP[16:0];
        end
        else if (x_out)
        begin
/* the mouse's X now, its Y in the next clock */
            km_type   <= T_X;
            km_data   <= ms_dx[7:0];
            km_strobe <= 1'b1;
            y_due     <= 1'b1;
        end
    end

endmodule

/* other files keep the default net type */
`default_nettype wire
