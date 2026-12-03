/* osd_joy -- the four joysticks as loader keys while the ESP32's screen (OSD) is open, 10CL025 builds */
/* All four act the same: the I/O board's two DB9 joysticks and the pad board's two pads (md_pads.v). */
/* keys (the lkeys bits, ESP32/v2/src/hw.h K_*): 1 Up, 2 Down, 3 Left (page up), 4 Right (page down), */
/* 5 Enter, 9 Back. Enter = a joystick's button; on a Mega Drive pad A, C or Start, Back = its B. */
/* Another joystick in a pad board socket: pin 6 = Enter, pin 9 = Back. */
/* While the OSD is closed keys = 0: the machines keep their joysticks to themselves (the */
/* browser is opened with F12 only). */

`default_nettype none

module osd_joy
(
input  wire        clk,
input  wire        osd_on,
/* the DB9 joysticks, pins as they are: {fire, right, left, down, up}, active low */
input  wire [4:0]  joy1_n,
input  wire [4:0]  joy2_n,
/* the pads (md_pads): {Mode, X, Y, Z, Start, C, B, A, Up, Down, Left, Right}, active high */
input  wire [11:0] pad1,
input  wire [11:0] pad2,
input  wire        md1,
input  wire        md2,
output reg  [17:0] keys
);

/* the lkeys bits */
localparam integer K_UP    = 1;
localparam integer K_DOWN  = 2;
localparam integer K_LEFT  = 3;
/* right, Enter, Back */
localparam integer K_RIGHT = 4;
localparam integer K_ENTER = 5;
localparam integer K_BACK  = 9;
/* the bits of a pad word */
localparam integer P_RIGHT = 0;
localparam integer P_LEFT  = 1;
localparam integer P_DOWN  = 2;
/* up, the buttons A, B */
localparam integer P_UP    = 3;
localparam integer P_A     = 4;
localparam integer P_B     = 5;
/* C, Start */
localparam integer P_C     = 6;
localparam integer P_START = 7;
/* the bits of a joystick word */
localparam integer J_UP    = 0;
localparam integer J_DOWN  = 1;
localparam integer J_LEFT  = 2;
/* right, fire */
localparam integer J_RIGHT = 3;
localparam integer J_FIRE  = 4;
/* joystick 2 starts at this bit of the joystick word */
localparam integer J2      = 5;

/* the joysticks and the OSD state through two flip-flops (they come from outside or another clock) */
reg  [9:0] r_j_s1;
reg  [9:0] r_j_s2;
reg  [1:0] r_osd_s;
/* both joysticks, active high */
wire [9:0] w_j;
/* the directions and buttons of all four */
wire       w_up;
wire       w_down;
wire       w_left;
wire       w_right;
/* Enter and Back */
wire       w_enter;
wire       w_back;

/* joystick 1 is the lower half */
assign w_j     = ~r_j_s2;
assign w_up    = w_j[J_UP] | w_j[J2 + J_UP] | pad1[P_UP] | pad2[P_UP];
assign w_down  = w_j[J_DOWN] | w_j[J2 + J_DOWN] | pad1[P_DOWN] | pad2[P_DOWN];
/* left and right */
assign w_left  = w_j[J_LEFT] | w_j[J2 + J_LEFT] | pad1[P_LEFT] | pad2[P_LEFT];
assign w_right = w_j[J_RIGHT] | w_j[J2 + J_RIGHT] | pad1[P_RIGHT] | pad2[P_RIGHT];
/* Enter: the DB9 buttons, a Mega Drive pad's A / C / Start, another joystick's pin 6 (B) */
assign w_enter = w_j[J_FIRE] | w_j[J2 + J_FIRE] |
                 (md1 ? (pad1[P_A] | pad1[P_C] | pad1[P_START]) : pad1[P_B]) |
                 (md2 ? (pad2[P_A] | pad2[P_C] | pad2[P_START]) : pad2[P_B]);
/* Back: a Mega Drive pad's B, another joystick's pin 9 (C) */
assign w_back  = (md1 ? pad1[P_B] : pad1[P_C]) | (md2 ? pad2[P_B] : pad2[P_C]);

/* synchronise, then the keys while the OSD is open */
always @(posedge clk)
begin
    r_j_s1  <= {joy2_n, joy1_n};
    r_j_s2  <= r_j_s1;
    r_osd_s <= {r_osd_s[0], osd_on};
    keys    <= 18'd0;
/* only while the ESP32's screen is shown */
    if (r_osd_s[1])
    begin
        keys[K_UP]    <= w_up;
        keys[K_DOWN]  <= w_down;
        keys[K_LEFT]  <= w_left;
        keys[K_RIGHT] <= w_right;
        keys[K_ENTER] <= w_enter;
        keys[K_BACK]  <= w_back;
    end
end

endmodule

/* other files keep the default net type */
`default_nettype wire
