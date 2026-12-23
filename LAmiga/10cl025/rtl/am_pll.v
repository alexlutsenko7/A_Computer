/* am_pll -- LAmiga: the Amiga's PLL for the board's 50 MHz oscillator. */
/* */
/* The Minimig core's clock module (../../MINIMIG/rtl/clock/amiga_clk.v, unchanged) instantiates a */
/* PLL called amiga_clk_altera, written in the MiST port for a 27 MHz input. This file is that */
/* module for 50 MHz, so the core's file stays as it is: */
/* c0  clk_sdram  113.33 MHz, shifted by SD_PHASE_PS; LAmiga.v forwards it inverted to the SDRAM's */
/*                clock pin through a DDIO output, as the other machines (DDR_TEST, sdram_ram.v) */
/* c1  clk_114    113.33 MHz: the SDRAM controller and the CPU */
/* c2  clk_28     28.33 MHz: the chipset (4 x the 7.08 MHz bus clock) */
/* 50 x 34 / 15 = 113.33 MHz: a real PAL Amiga's 28.375 MHz is 0.15 % faster (the MiST port runs */
/* 1.1 % fast); the picture is 31.2 kHz / 49.9 Hz with the line doubler (PAL). */
`default_nettype none

module amiga_clk_altera (
    input  wire areset,
    input  wire inclk0,
    output wire c0,
    output wire c1,
    output wire c2,
    output wire locked
);

/* the SDRAM clock's shift before its inversion (requested; the PLL's steps are 1/8 VCO period) */
localparam SD_PHASE_PS = "1250";

/* the PLL's five clock outputs; three are used */
wire [4:0] clk;

altpll #(
    .bandwidth_type          ("AUTO"),
    .clk0_divide_by          (15),
    .clk0_duty_cycle         (50),
    .clk0_multiply_by        (34),
    .clk0_phase_shift        (SD_PHASE_PS),
    .clk1_divide_by          (15),
    .clk1_duty_cycle         (50),
    .clk1_multiply_by        (34),
    .clk1_phase_shift        ("0"),
    .clk2_divide_by          (30),
    .clk2_duty_cycle         (50),
    .clk2_multiply_by        (17),
    .clk2_phase_shift        ("0"),
    .compensate_clock        ("CLK1"),
    .inclk0_input_frequency  (20000),
    .intended_device_family  ("Cyclone 10 LP"),
    .lpm_type                ("altpll"),
    .operation_mode          ("NORMAL"),
    .pll_type                ("AUTO"),
    .port_areset             ("PORT_USED"),
    .port_inclk0             ("PORT_USED"),
    .port_locked             ("PORT_USED"),
    .port_clk0               ("PORT_USED"),
    .port_clk1               ("PORT_USED"),
    .port_clk2               ("PORT_USED"),
    .port_clk3               ("PORT_UNUSED"),
    .port_clk4               ("PORT_UNUSED"),
    .self_reset_on_loss_lock ("OFF"),
    .width_clock             (5)
) altpll_component (
    .areset (areset),
    .inclk  ({1'b0, inclk0}),
    .clk    (clk),
    .locked (locked)
);

/* the three clocks */
assign c0 = clk[0];
assign c1 = clk[1];
assign c2 = clk[2];

endmodule

/* other files keep the default net type */
`default_nettype wire
