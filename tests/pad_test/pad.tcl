# pad.tcl -- driver for pad_test (quartus_stp -t pad.tcl COMMAND ...)
#   sel 0|1          select lines off (pulled high by the board) / driven with the 6-button cycle
#   watch SECONDS    print the pads every time something changes
set hw [lindex [get_hardware_names] 0]
set dev [lindex [get_device_names -hardware_name $hw] 0]
start_insystem_source_probe -hardware_name $hw -device_name $dev
proc b2d {b} { set v 0; foreach c [split $b ""] { set v [expr {$v * 2 + $c}] }; return $v }
proc field {bits hi lo} { set n [string length $bits]; return [b2d [string range $bits [expr {$n - 1 - $hi}] [expr {$n - 1 - $lo}]]] }
# names of the pressed (low) bits of a 6-bit reading
proc low {v names} { set s ""; for {set i 0} {$i < 6} {incr i} { if {!(($v >> $i) & 1) && [lindex $names $i] != "-"} { lappend s [lindex $names $i] } }; return $s }
proc pad {n live ph0 ph1 ph5 ph6 sel} {
    set s "PAD$n live: \[[low $live {Up Down Left Right B C}]\]"
    if {$sel} {
        if {(($ph1 >> 2) & 3) != 0} { return "$s   (no pad answers: Left/Right not low with select low)" }
        set six [expr {($ph5 & 15) == 0}]
        set b [concat [low $ph0 {Up Down Left Right B C}] [low $ph1 {- - - - A Start}]]
        if {$six} { set b [concat $b [low $ph6 {Z Y X Mode - -}]] }
        append s [format "   %s-button: \[%s\]" [expr {$six ? 6 : 3}] $b]
    }
    return $s
}
proc show {} {
    set p [read_probe_data -instance_index 0]
    set id [format %08X [field $p 100 69]]
    set sel [field $p 0 0]
    set raw [field $p 68 57]
    set a [pad 1 [expr {$raw & 63}] [field $p 56 51] [field $p 50 45] [field $p 44 39] [field $p 38 33] $sel]
    set b [pad 2 [expr {$raw >> 6}] [field $p 32 27] [field $p 26 21] [field $p 20 15] [field $p 14 9] $sel]
    return [list $id [format "raw %03X  %s | %s" $raw $a $b] [field $p 8 1]]
}
set cmd [lindex $argv 0]
if {$cmd == "sel"} {
    write_source_data -instance_index 0 -value [lindex $argv 1]
}
lassign [show] id line fr
puts "ID $id (expect 50414431) frames $fr"
if {$cmd == "watch"} {
    set t [expr {[clock milliseconds] + [lindex $argv 1] * 1000}]
    set last ""
    puts "[clock format [clock seconds] -format %T] $line"
    while {[clock milliseconds] < $t} {
        lassign [show] id line fr
        if {$line != $last} { puts "[clock format [clock seconds] -format %T] $line"; set last $line }
        after 50
    }
} else {
    puts $line
}
end_insystem_source_probe
