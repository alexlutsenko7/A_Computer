# reads the KBUF memory (2048 bytes) and prints it as hex
set hw [lindex [get_hardware_names] 0]
set dev [lindex [get_device_names -hardware_name $hw] 0]
begin_memory_edit -hardware_name $hw -device_name $dev
set d [read_content_from_memory -instance_index 0 -start_address 0 -word_count 2048 -content_in_hex]
end_memory_edit
puts "DATA $d"
