#include <tcl.h>
#include <cstdio>
#include <cstring>
static int fails = 0;
static void check(Tcl_Interp* ip, const char* script, const char* expect) {
	int rc = Tcl_Eval(ip, script);
	const char* r = Tcl_GetStringResult(ip);
	if (rc != TCL_OK || strcmp(r, expect) != 0) { printf("FAIL: %s\n  rc=%d got [%s] expected [%s]\n", script, rc, r, expect); ++fails; }
}
static char* trace(ClientData, Tcl_Interp* ip, const char* n, const char*, int flags) {
	if (flags & TCL_TRACE_WRITES) printf("  trace write %s\n", n);
	return nullptr;
}
int main() {
	Tcl_Interp* ip = Tcl_CreateInterp();
	check(ip, "set a 5; expr {$a * 2 + 1}", "11");
	check(ip, "expr {3/2}", "1");
	check(ip, "expr {3.0/2}", "1.5");
	check(ip, "expr {-7 % 3}", "2");
	check(ip, "expr {1 < 2 && \"abc\" eq \"abc\"}", "1");
	check(ip, "expr {0x10 | 1}", "17");
	check(ip, "list a {b c} \"d e\" {}", "a {b c} {d e} {}");
	check(ip, "llength {a {b c} d}", "3");
	check(ip, "lindex {a {b c} d} 1", "b c");
	check(ip, "lindex {a {b c} d} end", "d");
	check(ip, "proc f {x {y 10}} { return [expr {$x + $y}] }; f 1", "11");
	check(ip, "f 1 2", "3");
	check(ip, "set s 0; foreach i {1 2 3 4} { incr s $i }; set s", "10");
	check(ip, "set s 0; for {set i 0} {$i < 10} {incr i} { if {$i == 5} break; incr s }; set s", "5");
	check(ip, "if {0} {set r a} elseif {1} {set r b} else {set r c}", "b");
	check(ip, "set l {}; lappend l x; lappend l {y z}; set l", "x {y z}");
	check(ip, "string toupper abc", "ABC");
	check(ip, "format {%02x-%s} 10 hi", "0a-hi");
	check(ip, "set env(HOME) /usb; set env(HOME)", "/usb");
	check(ip, "catch {error boom} msg; set msg", "boom");
	check(ip, "dict get [dict create a 1 b 2] b", "2");
	check(ip, "namespace eval openmsx { proc g {} { return ok } }; openmsx::g", "ok");
	check(ip, "g", "ok");
	check(ip, "set x [list 1 2]; set y \"[lindex $x 0]$x\"", "11 2");
	check(ip, "proc h args { llength $args }; h a b c", "3");
	check(ip, "set gv 1; proc k {} { global gv; incr gv }; k; set gv", "2");
	check(ip, "switch -glob abc { a* { set r yes } default { set r no } }", "yes");
	Tcl_TraceVar(ip, "tv", TCL_TRACE_WRITES, trace, nullptr);
	check(ip, "set tv 3", "3");
	Tcl_Obj* o = Tcl_NewDoubleObj(0.1); Tcl_IncrRefCount(o);
	if (strcmp(Tcl_GetString(o), "0.1")) { printf("FAIL double fmt %s\n", Tcl_GetString(o)); ++fails; }
	Tcl_DecrRefCount(o);
	printf("%s (%d falhas)\n", fails ? "FALHOU" : "OK", fails);
	return fails != 0;
}
