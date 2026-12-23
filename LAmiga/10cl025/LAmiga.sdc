# LAmiga timing constraints

create_clock -name CLOCK_50 -period 20.000 [get_ports CLOCK_50]
derive_pll_clocks
derive_clock_uncertainty

set clk_sdram u_clk|amiga_clk_i|altpll_component|auto_generated|pll1|clk[0]
set clk_114   u_clk|amiga_clk_i|altpll_component|auto_generated|pll1|clk[1]
set clk_28    u_clk|amiga_clk_i|altpll_component|auto_generated|pll1|clk[2]
set clk56     u_pll2|altpll_component|auto_generated|pll1|clk[0]

# remote update block clock (KEY1 -> machine menu): CLOCK_50 / 4 from a counter bit
create_generated_clock -name ruclk -source [get_ports CLOCK_50] -divide_by 4 [get_registers {ru_div[1]}]

# The core's SPI clock (am_spi.v): the loader's flash pass-through clock, inverted and registered on
# the falling edge; 2 clocks of 56 MHz per half period. Asynchronous to the core (two-stage synchronisers in
# the slaves) and to the loader (data placed clocks away from the edges, am_spi.v).
create_clock -name mspi_sck -period 71.400 [get_registers {am_spi:u_spi|m_sck}]

#------------------------------------------------------------------------------
# The core (as the MiST port's constraints): the CPU runs on the 114 MHz clock with a 28 MHz
# clock enable; the chipset's 28 MHz signals are read by the 114 MHz side four clocks later.
#------------------------------------------------------------------------------
set_multicycle_path -from [get_registers {TG68K:u_cpu|TG68KdotC_Kernel:pf68K_Kernel_inst|*}] -setup 4
set_multicycle_path -from [get_registers {TG68K:u_cpu|TG68KdotC_Kernel:pf68K_Kernel_inst|*}] -hold 3
# ... but the SDRAM controller takes the CPU's address and data three clocks after the clock enable that
# changed them (enaWRreg at ph14 / ph6, slots taken at ph1 / ph9; sdram_ctrl.v), so those paths have three
# (four let 29 ns paths pass that fail on the board: corrupted fast RAM and Kickstart reads, 2026-12-19)
set_multicycle_path -from [get_registers {TG68K:u_cpu|TG68KdotC_Kernel:pf68K_Kernel_inst|*}] -to [get_registers {sdram_ctrl:u_sdram|*}] -setup 3
set_multicycle_path -from [get_registers {TG68K:u_cpu|TG68KdotC_Kernel:pf68K_Kernel_inst|*}] -to [get_registers {sdram_ctrl:u_sdram|*}] -hold 2
set_multicycle_path -from [get_clocks $clk_28] -to [get_clocks $clk_114] -setup 4
set_multicycle_path -from [get_clocks $clk_28] -to [get_clocks $clk_114] -hold 3
# the Zorro III RAM's base address (TG68K.vhd): written once by the Kickstart's autoconfig, static
# afterwards; the address decoding that reads it has two clocks (several clocks pass between the
# write and the next bus cycle that uses it)
set_multicycle_path -from [get_registers {TG68K:u_cpu|z3ram_base*}] -setup 2
set_multicycle_path -from [get_registers {TG68K:u_cpu|z3ram_base*}] -hold 1

#------------------------------------------------------------------------------
# SDRAM (pin model as LSpectrum / DDR_TEST / LNext; 113.33 MHz). The controller (sdram_ctrl.v,
# CAS latency 3) takes each word at the second clock edge after the one it was launched from.
#------------------------------------------------------------------------------
create_generated_clock -name sdram_clk -source [get_pins $clk_sdram] -invert [get_ports DRAM_CLK]

set sdram_out [get_ports {DRAM_ADDR[*] DRAM_BA[*] DRAM_CS_N DRAM_RAS_N DRAM_CAS_N DRAM_WE_N DRAM_LDQM DRAM_UDQM DRAM_DQ[*]}]
set_output_delay -clock sdram_clk -max  2.0 $sdram_out
set_output_delay -clock sdram_clk -min -1.3 $sdram_out
set_input_delay  -clock sdram_clk -max  6.5 [get_ports {DRAM_DQ[*]}]
set_input_delay  -clock sdram_clk -min  2.5 [get_ports {DRAM_DQ[*]}]

set_multicycle_path -from [get_clocks sdram_clk] -to [get_clocks $clk_114] -setup -end 2
set_false_path -to [get_ports DRAM_CKE]

#------------------------------------------------------------------------------
# Clock domains
#------------------------------------------------------------------------------
# The machine's clocks (114 / 28 MHz and the SDRAM's) come from one PLL and are timed against each
# other. clk56 (second PLL: tape loader, ESP32 link) is asynchronous to them: every signal between
# the two goes through a synchroniser or is held until it is read. The core's SPI clock, CLOCK_50
# and ruclk are asynchronous to all.
set_clock_groups -asynchronous \
    -group [get_clocks CLOCK_50] \
    -group [get_clocks ruclk] \
    -group [get_clocks $clk56] \
    -group [get_clocks mspi_sck] \
    -group [get_clocks [list $clk_sdram $clk_114 $clk_28 sdram_clk]]

#------------------------------------------------------------------------------
# Board I/O: asynchronous or not timing-critical
#------------------------------------------------------------------------------
set_false_path -from [get_ports {RESET_N KEY1 KB_IN KB_OUT JOY1_* JOY2_* BT_BCLK BT_LRCK BT_RX}]
set_false_path -from [get_ports {ESP_SCK ESP_MOSI ESP_CS_N}]
set_false_path -to   [get_ports {ESP_MISO ESP_IRQ}]
set_false_path -to   [get_ports {VGA_R[*] VGA_G[*] VGA_B[*] VGA_HS VGA_VS AUDIO_AY AUDIO_BEEP BT_DATA BT_TX LEDR}]

# the pad board on header U7 (lines through two flip-flops, select changes every 10 us)
set_false_path -from [get_ports {PAD1_N[*] PAD2_N[*]}]
set_false_path -to   [get_ports {PAD1_SEL PAD2_SEL}]
