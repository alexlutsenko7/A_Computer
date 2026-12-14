# LDuke timing constraints

create_clock -name CLOCK_50 -period 20.000 [get_ports CLOCK_50]
derive_pll_clocks
derive_clock_uncertainty

# lq_pll: c0 = 132 MHz (SDRAM side), c1 = 132 MHz delayed (SDRAM clock), c2 = 66 MHz (CPU), edges aligned
set clk_sd  u_pll|altpll_component|auto_generated|pll1|clk[0]
set clk_sdo u_pll|altpll_component|auto_generated|pll1|clk[1]
set clk     u_pll|altpll_component|auto_generated|pll1|clk[2]
set pclk    u_vpll|altpll_component|auto_generated|pll1|clk[1]

# remote update block clock (KEY1 -> machine menu): CLOCK_50 / 4 from a counter bit
create_generated_clock -name ruclk -source [get_ports CLOCK_50] -divide_by 4 [get_registers {ru_div[1]}]

#------------------------------------------------------------------------------
# SDRAM (as LSpectrum / DDR_TEST, here at 132 MHz)
#------------------------------------------------------------------------------
create_generated_clock -name sdram_clk -source [get_pins $clk_sdo] -invert [get_ports DRAM_CLK]

set sdram_out [get_ports {DRAM_ADDR[*] DRAM_BA[*] DRAM_CS_N DRAM_RAS_N DRAM_CAS_N DRAM_WE_N DRAM_LDQM DRAM_UDQM DRAM_DQ[*]}]
set_output_delay -clock sdram_clk -max  2.0 $sdram_out
set_output_delay -clock sdram_clk -min -1.3 $sdram_out
# CAS latency 3 at 132 MHz: tAC 5.0 ns (W9825G6KH-6) + 0.5 ns board
set_input_delay  -clock sdram_clk -max  5.5 [get_ports {DRAM_DQ[*]}]
set_input_delay  -clock sdram_clk -min  2.5 [get_ports {DRAM_DQ[*]}]

set_multicycle_path -from [get_clocks sdram_clk] -to [get_clocks $clk_sd] -setup -end 2
set_false_path -to [get_ports DRAM_CKE]

#------------------------------------------------------------------------------
# Clock domains
#------------------------------------------------------------------------------
# clk (66 MHz: CPU, registers, sound, ESP32 link) and clk_sd (132 MHz, the same PLL, aligned edges) are timed
# against each other: lq_bus answers the CPU only on the clk_sd edges between two clk edges (a full clk_sd
# period), the CPU's bus signals are taken one clk_sd period after they change. CLOCK_50 (remote update
# divider), ruclk and the pixel clock are asynchronous: the video crosses with toggles and synchronisers,
# the palette and the line buffers are dual-clock block RAMs, the OSD as the other machines.
set_clock_groups -asynchronous \
    -group [get_clocks CLOCK_50] \
    -group [get_clocks ruclk] \
    -group [get_clocks [list $clk $clk_sd $clk_sdo sdram_clk]] \
    -group [get_clocks $pclk]

#------------------------------------------------------------------------------
# Board I/O: asynchronous or not timing-critical
#------------------------------------------------------------------------------
set_false_path -from [get_ports {RESET_N KEY1 KB_IN KB_OUT JOY1_* JOY2_* BT_BCLK BT_LRCK BT_RX}]
set_false_path -from [get_ports {PAD1_N[*] PAD2_N[*]}]
set_false_path -to   [get_ports {PAD1_SEL PAD2_SEL}]
set_false_path -from [get_ports {ESP_SCK ESP_MOSI ESP_CS_N}]
set_false_path -to   [get_ports {ESP_MISO ESP_IRQ}]
set_false_path -to   [get_ports {VGA_R[*] VGA_G[*] VGA_B[*] VGA_HS VGA_VS AUDIO_AY AUDIO_BEEP BT_DATA BT_TX LEDR}]
# the configuration flash (active-serial block, flash_if.v): the boot ROM's byte shifter at 14 MHz, far from any limit
set_false_path -from [get_keepers {*u_asmi~ALTERA_*}]
set_false_path -to   [get_keepers {*u_asmi~ALTERA_*}]
