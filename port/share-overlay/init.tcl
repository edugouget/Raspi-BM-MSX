# MSXPi - init.tcl reduzido. O openMSX executa este arquivo na partida. Ele traz
# os auxiliares que os scripts do openMSX esperam (help, set_help_text...) e
# carrega os scripts de share/scripts (copiados do openMSX), sem a parte de
# OSD/GUI, que nao existe no Pi.

namespace eval openmsx {

proc set_help_text {command help} {
	set ::openmsx::help_text($command) $help
}
proc set_help_proc {command procname} {
	set ::openmsx::help_proc($command) $procname
}
# sem completar com Tab no console do MSXPi
proc set_tabcompletion_proc {args} {}
proc tabcompletion {args} { return {} }
# todos os scripts sao carregados na partida (sem carga sob demanda)
proc register_lazy {args} {}
proc lazy_execute_all {} {}

proc data_file {file} {
	set f $::env(OPENMSX_USER_DATA)/$file
	if {[file exists $f]} { return $f }
	return $::env(OPENMSX_SYSTEM_DATA)/$file
}

# usada pelo comando help (C++) para listar os comandos com ajuda
proc all_command_names_with_help {} {
	set result [array names ::openmsx::help_text]
	foreach c [array names ::openmsx::help_proc] { lappend result $c }
	return $result
}
proc all_command_names {} { return [info commands] }
proc is_command_name {name} { expr {[info commands ::$name] ne ""} }

# help <comando> para comandos definidos em Tcl
proc help {args} {
	set command [lindex $args 0]
	if {[info exists ::openmsx::help_proc($command)]} {
		return [eval [linsert $args 0 $::openmsx::help_proc($command)]]
	} elseif {[info exists ::openmsx::help_text($command)]} {
		return $::openmsx::help_text($command)
	} elseif {[info commands $command] ne ""} {
		error "No help for command: $command"
	} else {
		error "Unknown command: $command"
	}
}

} ;# namespace openmsx

# equivalentes ao 'namespace import openmsx::*' do init.tcl original
proc set_help_text {command help} { openmsx::set_help_text $command $help }
proc set_help_proc {command procname} { openmsx::set_help_proc $command $procname }
proc set_tabcompletion_proc {args} {}
proc data_file {file} { openmsx::data_file $file }
proc register_lazy {args} {}

if {![info exists ::tcl_platform(platform)]} {
	set ::tcl_platform(platform) unix
	set ::tcl_platform(os) MSXPi
	set ::tcl_platform(byteOrder) littleEndian
}

set_help_text set_help_text {Associate a help-text with a Tcl proc.}
set_help_text set_help_proc {Associate a help-proc with a Tcl proc.}

# carrega share/scripts/*.tcl (e user/share/scripts, que tem preferencia)
namespace eval openmsx {
	set msxpi_scripts [list]
	foreach dir [list $::env(OPENMSX_USER_DATA)/scripts $::env(OPENMSX_SYSTEM_DATA)/scripts] {
		foreach f [glob -nocomplain -directory $dir -tails *.tcl] {
			if {[lsearch -exact $msxpi_scripts $f] < 0} { lappend msxpi_scripts $f }
		}
	}
	# fora: GUI/OSD (nao existe no Pi), reverse/replay (desligado no port),
	# teclas do openMSX (o MSXPi tem as suas) e scripts carregados por outros
	set msxpi_skip {
		_trainerdefs.tcl _cashandler.tcl cashandler.tcl _reverse.tcl reverse.tcl
		_osd.tcl _osd_menu.tcl osd_menu.tcl _osd_widgets.tcl _osd_nemesis.tcl
		_metal_gear_overlay.tcl _mog-overlay.tcl _music_keyboard.tcl _scc_toys.tcl
		_vdp_busy.tcl _vdp_access_test.tcl _test_machines_and_extensions.tcl
		_tas_tools.tcl _multi_screenshot.tcl _shuffler.tcl
		_tcl_bridge.tcl _vgmrecorder.tcl _record_channels.tcl _record_chunks.tcl
		autoplug.tcl create_user_dirs.tcl keybindings.tcl lazy.tcl mode.tcl
		pause_on_lost_focus.tcl screenshot.tcl session_management.tcl sdcdb.tcl
	}
	foreach script [lsort $msxpi_scripts] {
		if {[lsearch -exact $msxpi_skip $script] >= 0} continue
		if {[catch {namespace eval :: [list source [data_file scripts/$script]]} err]} {
			catch {message "init.tcl: erro em $script: $err" warning}
		}
	}
}
