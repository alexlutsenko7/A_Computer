# LNES on the 10CL025: the pad board on header U7 (lines through two flip-flops, select changes every 10 us)
set_false_path -from [get_ports {PAD1_N[*] PAD2_N[*]}]
set_false_path -to   [get_ports {PAD1_SEL PAD2_SEL}]
