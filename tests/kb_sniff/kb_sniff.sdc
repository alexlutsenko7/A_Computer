create_clock -name clk50 -period 20.000 [get_ports CLOCK_50]
set_false_path -from [get_ports {KB_OUT KB_IN}]
set_false_path -to [get_ports LEDR]
