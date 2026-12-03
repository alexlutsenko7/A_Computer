# pad_test -- timing constraints
# The 50 MHz oscillator
create_clock -name CLOCK_50 -period 20.000 [get_ports CLOCK_50]
derive_clock_uncertainty
# The pad lines are asynchronous (two flip-flops inside); select and the LED are slow
set_false_path -from [get_ports {PAD1[*] PAD2[*]}]
set_false_path -to [get_ports {PAD1_SEL PAD2_SEL LEDR}]
