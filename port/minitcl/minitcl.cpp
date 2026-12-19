// MSXPi mini-Tcl: implementacao reduzida da API C do Tcl usada pelo openMSX.
// Veja port/include/tcl.h para o escopo.

#include <tcl.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <regex>
#include <set>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

// ---------------------------------------------------------------------------
// Tcl_Obj
// ---------------------------------------------------------------------------

enum class ObjType { None, Int, Double, List, Dict, Bytes };

struct Tcl_Obj {
	int refCount = 0;
	bool strValid = true;
	std::string str;
	ObjType type = ObjType::None;
	int64_t i = 0;
	double d = 0.0;
	std::vector<Tcl_Obj*> list;                          // List e Dict (k,v,k,v...)
	std::vector<unsigned char> bytes;
};

static void clearInternal(Tcl_Obj* o);

extern "C" void Tcl_IncrRefCount(Tcl_Obj* o) { ++o->refCount; }
extern "C" void Tcl_DecrRefCount(Tcl_Obj* o)
{
	if (--o->refCount <= 0) {
		clearInternal(o);
		delete o;
	}
}
extern "C" int Tcl_IsShared(Tcl_Obj* o) { return o->refCount > 1; }

static void clearInternal(Tcl_Obj* o)
{
	if (o->type == ObjType::List || o->type == ObjType::Dict) {
		for (auto* e : o->list) Tcl_DecrRefCount(e);
		o->list.clear();
	}
	o->bytes.clear();
	o->type = ObjType::None;
}

static std::string formatDouble(double d)
{
	if (std::isinf(d)) return d > 0 ? "Inf" : "-Inf";
	if (std::isnan(d)) return "NaN";
	char buf[64];
	for (int prec = 1; prec <= 17; ++prec) {
		snprintf(buf, sizeof(buf), "%.*g", prec, d);
		if (strtod(buf, nullptr) == d) break;
	}
	std::string s = buf;
	if (s.find_first_of(".eEn") == std::string::npos) s += ".0";
	return s;
}

static bool needsBraces(std::string_view s)
{
	if (s.empty()) return true;
	if (s[0] == '#' || s[0] == '{' || s[0] == '"') return true;
	for (char c : s) {
		if (isspace((unsigned char)c) || c == '[' || c == ']' || c == '$' ||
		    c == ';' || c == '\\' || c == '"' || c == '{' || c == '}') return true;
	}
	return false;
}

static bool bracesBalanced(std::string_view s)
{
	int depth = 0;
	for (size_t k = 0; k < s.size(); ++k) {
		if (s[k] == '\\') { if (k + 1 == s.size()) return false; ++k; continue; }
		if (s[k] == '{') ++depth;
		else if (s[k] == '}') { if (--depth < 0) return false; }
	}
	return depth == 0;
}

static void appendListElement(std::string& out, std::string_view e)
{
	if (!out.empty()) out += ' ';
	if (!needsBraces(e)) { out += e; return; }
	if (bracesBalanced(e) && (e.empty() || e.back() != '\\')) {
		out += '{'; out += e; out += '}'; return;
	}
	for (char c : e) {
		if (strchr(" \t\n\r;[]${}\\\"", c)) out += '\\';
		out += c;
	}
}

static void updateString(Tcl_Obj* o)
{
	if (o->strValid) return;
	switch (o->type) {
	case ObjType::Int: o->str = std::to_string(o->i); break;
	case ObjType::Double: o->str = formatDouble(o->d); break;
	case ObjType::List:
	case ObjType::Dict: {
		std::string s;
		for (auto* e : o->list) {
			updateString(e);
			appendListElement(s, e->str);
		}
		o->str = std::move(s);
		break;
	}
	case ObjType::Bytes:
		o->str.assign(o->bytes.begin(), o->bytes.end());
		break;
	case ObjType::None: break;
	}
	o->strValid = true;
}

static void invalidateString(Tcl_Obj* o) { o->strValid = false; o->str.clear(); }

extern "C" Tcl_Obj* Tcl_NewObj() { return new Tcl_Obj(); }
extern "C" Tcl_Obj* Tcl_NewStringObj(const char* b, Tcl_Size len)
{
	auto* o = new Tcl_Obj();
	if (b) o->str.assign(b, len < 0 ? strlen(b) : size_t(len));
	return o;
}
extern "C" Tcl_Obj* Tcl_NewWideIntObj(Tcl_WideInt v)
{
	auto* o = new Tcl_Obj(); o->type = ObjType::Int; o->i = v; o->strValid = false; return o;
}
extern "C" Tcl_Obj* Tcl_NewIntObj(int v) { return Tcl_NewWideIntObj(v); }
extern "C" Tcl_Obj* Tcl_NewBooleanObj(int b) { return Tcl_NewWideIntObj(b != 0); }
extern "C" Tcl_Obj* Tcl_NewDoubleObj(double v)
{
	auto* o = new Tcl_Obj(); o->type = ObjType::Double; o->d = v; o->strValid = false; return o;
}
extern "C" Tcl_Obj* Tcl_NewByteArrayObj(const unsigned char* b, Tcl_Size len)
{
	auto* o = new Tcl_Obj(); o->type = ObjType::Bytes; o->strValid = false;
	if (b) o->bytes.assign(b, b + len); else o->bytes.resize(len);
	return o;
}
extern "C" Tcl_Obj* Tcl_NewListObj(Tcl_Size objc, Tcl_Obj* const objv[])
{
	auto* o = new Tcl_Obj(); o->type = ObjType::List; o->strValid = false;
	for (Tcl_Size k = 0; k < objc; ++k) { Tcl_IncrRefCount(objv[k]); o->list.push_back(objv[k]); }
	return o;
}
extern "C" Tcl_Obj* Tcl_NewDictObj()
{
	auto* o = new Tcl_Obj(); o->type = ObjType::Dict; o->strValid = false; return o;
}
extern "C" Tcl_Obj* Tcl_DuplicateObj(Tcl_Obj* src)
{
	auto* o = new Tcl_Obj();
	o->strValid = src->strValid; o->str = src->str;
	o->type = src->type; o->i = src->i; o->d = src->d; o->bytes = src->bytes;
	for (auto* e : src->list) { Tcl_IncrRefCount(e); o->list.push_back(e); }
	return o;
}

extern "C" void Tcl_SetStringObj(Tcl_Obj* o, const char* b, Tcl_Size len)
{
	clearInternal(o);
	o->str.assign(b ? b : "", b ? (len < 0 ? strlen(b) : size_t(len)) : 0);
	o->strValid = true;
}
extern "C" void Tcl_SetWideIntObj(Tcl_Obj* o, Tcl_WideInt v)
{
	clearInternal(o); o->type = ObjType::Int; o->i = v; invalidateString(o);
}
extern "C" void Tcl_SetIntObj(Tcl_Obj* o, int v) { Tcl_SetWideIntObj(o, v); }
extern "C" void Tcl_SetBooleanObj(Tcl_Obj* o, int b) { Tcl_SetWideIntObj(o, b != 0); }
extern "C" void Tcl_SetDoubleObj(Tcl_Obj* o, double v)
{
	clearInternal(o); o->type = ObjType::Double; o->d = v; invalidateString(o);
}
extern "C" unsigned char* Tcl_SetByteArrayObj(Tcl_Obj* o, const unsigned char* b, Tcl_Size len)
{
	clearInternal(o); o->type = ObjType::Bytes; invalidateString(o);
	if (b) o->bytes.assign(b, b + len); else o->bytes.assign(size_t(len), 0);
	return o->bytes.data();
}

extern "C" char* Tcl_GetStringFromObj(Tcl_Obj* o, Tcl_Size* len)
{
	updateString(o);
	if (len) *len = Tcl_Size(o->str.size());
	return o->str.data();
}
extern "C" char* Tcl_GetString(Tcl_Obj* o) { return Tcl_GetStringFromObj(o, nullptr); }
// texto completo (inclusive bytes NUL de strings binarias)
static std::string_view strOf(Tcl_Obj* o) { Tcl_GetStringFromObj(o, nullptr); return o->str; }

// ---------------------------------------------------------------------------
// Interp (declaracao antecipada para mensagens de erro)
// ---------------------------------------------------------------------------

struct Command {
	std::string name;
	Tcl_ObjCmdProc* proc = nullptr;
	ClientData cd = nullptr;
	Tcl_CmdDeleteProc* deleteProc = nullptr;
	// comandos internos implementados em C++
	std::function<int(Tcl_Interp*, std::vector<Tcl_Obj*>&)> builtin;
};

struct Trace {
	int flags;
	Tcl_VarTraceProc* proc;
	ClientData cd;
};

struct Var {
	Tcl_Obj* value = nullptr;
	std::vector<Trace> traces;
	std::string linkTo;     // 'global'/'upvar': nome da variavel no frame alvo
	int linkFrame = -1;
};

struct Frame {
	std::map<std::string, Var> vars;
};

struct Tcl_Interp {
	std::map<std::string, std::unique_ptr<Command>> commands;
	std::vector<Frame> frames;  // frames[0] = global
	Tcl_Obj* result = nullptr;
	bool deleted = false;
	int nestLevel = 0;
	std::string curNs;   // namespace corrente ("" = global)
};

static void setResult(Tcl_Interp* interp, Tcl_Obj* o)
{
	if (!interp) return;
	Tcl_IncrRefCount(o);
	if (interp->result) Tcl_DecrRefCount(interp->result);
	interp->result = o;
}
static void setResultStr(Tcl_Interp* interp, std::string_view s)
{
	setResult(interp, Tcl_NewStringObj(s.data(), Tcl_Size(s.size())));
}
static int error(Tcl_Interp* interp, std::string_view msg)
{
	setResultStr(interp, msg);
	return TCL_ERROR;
}

// ---------------------------------------------------------------------------
// conversoes numericas
// ---------------------------------------------------------------------------

static bool parseInt(std::string_view s, int64_t& out)
{
	while (!s.empty() && isspace((unsigned char)s.front())) s.remove_prefix(1);
	while (!s.empty() && isspace((unsigned char)s.back())) s.remove_suffix(1);
	if (s.empty()) return false;
	bool neg = false;
	if (s[0] == '-' || s[0] == '+') { neg = s[0] == '-'; s.remove_prefix(1); }
	if (s.empty()) return false;
	int base = 10;
	if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s.remove_prefix(2); }
	else if (s.size() > 2 && s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) { base = 2; s.remove_prefix(2); }
	else if (s.size() > 2 && s[0] == '0' && (s[1] == 'o' || s[1] == 'O')) { base = 8; s.remove_prefix(2); }
	uint64_t v = 0;
	for (char c : s) {
		int dgt;
		if (c >= '0' && c <= '9') dgt = c - '0';
		else if (c >= 'a' && c <= 'f') dgt = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F') dgt = c - 'A' + 10;
		else return false;
		if (dgt >= base) return false;
		v = v * base + dgt;
	}
	out = neg ? -int64_t(v) : int64_t(v);
	return true;
}

static bool parseDouble(std::string_view s, double& out)
{
	std::string tmp(s);
	const char* p = tmp.c_str();
	while (isspace((unsigned char)*p)) ++p;
	if (!*p) return false;
	char* end;
	errno = 0;
	out = strtod(p, &end);
	if (end == p) return false;
	while (isspace((unsigned char)*end)) ++end;
	return *end == 0;
}

static bool parseBool(std::string_view s, bool& out)
{
	int64_t i;
	if (parseInt(s, i)) { out = i != 0; return true; }
	double d;
	if (parseDouble(s, d)) { out = d != 0.0; return true; }
	std::string l(s);
	for (auto& c : l) c = char(tolower((unsigned char)c));
	if (l == "true" || l == "yes" || l == "on")  { out = true;  return true; }
	if (l == "false" || l == "no" || l == "off") { out = false; return true; }
	return false;
}

extern "C" int Tcl_GetWideIntFromObj(Tcl_Interp* interp, Tcl_Obj* o, Tcl_WideInt* out)
{
	if (o->type == ObjType::Int) { *out = o->i; return TCL_OK; }
	if (o->type == ObjType::Double && o->d == std::floor(o->d)) { *out = Tcl_WideInt(o->d); return TCL_OK; }
	updateString(o);
	int64_t v;
	if (parseInt(o->str, v)) { *out = v; return TCL_OK; }
	if (interp) error(interp, "expected integer but got \"" + o->str + "\"");
	return TCL_ERROR;
}
extern "C" int Tcl_GetIntFromObj(Tcl_Interp* interp, Tcl_Obj* o, int* out)
{
	Tcl_WideInt w;
	if (Tcl_GetWideIntFromObj(interp, o, &w) != TCL_OK) return TCL_ERROR;
	*out = int(w);
	return TCL_OK;
}
extern "C" int Tcl_GetDoubleFromObj(Tcl_Interp* interp, Tcl_Obj* o, double* out)
{
	if (o->type == ObjType::Double) { *out = o->d; return TCL_OK; }
	if (o->type == ObjType::Int) { *out = double(o->i); return TCL_OK; }
	updateString(o);
	int64_t i;
	if (parseInt(o->str, i)) { *out = double(i); return TCL_OK; }
	if (parseDouble(o->str, *out)) return TCL_OK;
	if (interp) error(interp, "expected floating-point number but got \"" + o->str + "\"");
	return TCL_ERROR;
}
extern "C" int Tcl_GetBooleanFromObj(Tcl_Interp* interp, Tcl_Obj* o, int* out)
{
	if (o->type == ObjType::Int) { *out = o->i != 0; return TCL_OK; }
	updateString(o);
	bool b;
	if (parseBool(o->str, b)) { *out = b; return TCL_OK; }
	if (interp) error(interp, "expected boolean value but got \"" + o->str + "\"");
	return TCL_ERROR;
}
extern "C" unsigned char* Tcl_GetByteArrayFromObj(Tcl_Obj* o, Tcl_Size* len)
{
	if (o->type != ObjType::Bytes) {
		updateString(o);
		std::vector<unsigned char> b(o->str.begin(), o->str.end());
		clearInternal(o);
		o->type = ObjType::Bytes;
		o->bytes = std::move(b);
		// string continua valida
	}
	if (len) *len = Tcl_Size(o->bytes.size());
	return o->bytes.data();
}
extern "C" unsigned char* Tcl_GetBytesFromObj(Tcl_Interp*, Tcl_Obj* o, Tcl_Size* len)
{
	return Tcl_GetByteArrayFromObj(o, len);
}

// ---------------------------------------------------------------------------
// listas
// ---------------------------------------------------------------------------

static bool splitList(std::string_view s, std::vector<std::string>& out, std::string* err)
{
	size_t p = 0, n = s.size();
	while (true) {
		while (p < n && isspace((unsigned char)s[p])) ++p;
		if (p >= n) return true;
		std::string elem;
		if (s[p] == '{') {
			int depth = 1; size_t start = ++p;
			while (p < n && depth) {
				if (s[p] == '\\' && p + 1 < n) { p += 2; continue; }
				if (s[p] == '{') ++depth; else if (s[p] == '}') --depth;
				++p;
			}
			if (depth) { if (err) *err = "unmatched open brace in list"; return false; }
			elem.assign(s.substr(start, p - 1 - start));
			if (p < n && !isspace((unsigned char)s[p])) {
				if (err) *err = "list element in braces followed by garbage";
				return false;
			}
		} else if (s[p] == '"') {
			++p;
			while (p < n && s[p] != '"') {
				if (s[p] == '\\' && p + 1 < n) { ++p; }
				elem += s[p++];
			}
			if (p >= n) { if (err) *err = "unmatched open quote in list"; return false; }
			++p;
		} else {
			while (p < n && !isspace((unsigned char)s[p])) {
				if (s[p] == '\\' && p + 1 < n) {
					++p;
					char c = s[p];
					switch (c) {
					case 'n': elem += '\n'; break;
					case 't': elem += '\t'; break;
					default: elem += c;
					}
					++p; continue;
				}
				elem += s[p++];
			}
		}
		out.push_back(std::move(elem));
	}
}

static int setListFromAny(Tcl_Interp* interp, Tcl_Obj* o)
{
	if (o->type == ObjType::List || o->type == ObjType::Dict) {
		o->type = ObjType::List;   // um dict e uma lista k v k v
		return TCL_OK;
	}
	updateString(o);
	std::vector<std::string> parts;
	std::string err;
	if (!splitList(o->str, parts, &err)) {
		if (interp) error(interp, err);
		return TCL_ERROR;
	}
	clearInternal(o);
	o->type = ObjType::List;
	for (auto& p : parts) {
		auto* e = Tcl_NewStringObj(p.data(), Tcl_Size(p.size()));
		Tcl_IncrRefCount(e);
		o->list.push_back(e);
	}
	return TCL_OK;
}

extern "C" int Tcl_ListObjLength(Tcl_Interp* interp, Tcl_Obj* o, Tcl_Size* len)
{
	if (o->type == ObjType::Dict) { *len = Tcl_Size(o->list.size()); return TCL_OK; }
	if (setListFromAny(interp, o) != TCL_OK) return TCL_ERROR;
	*len = Tcl_Size(o->list.size());
	return TCL_OK;
}
extern "C" int Tcl_ListObjIndex(Tcl_Interp* interp, Tcl_Obj* o, Tcl_Size idx, Tcl_Obj** out)
{
	if (o->type != ObjType::Dict && setListFromAny(interp, o) != TCL_OK) return TCL_ERROR;
	*out = (idx >= 0 && size_t(idx) < o->list.size()) ? o->list[idx] : nullptr;
	return TCL_OK;
}
extern "C" int Tcl_ListObjAppendElement(Tcl_Interp* interp, Tcl_Obj* o, Tcl_Obj* e)
{
	if (setListFromAny(interp, o) != TCL_OK) return TCL_ERROR;
	Tcl_IncrRefCount(e);
	o->list.push_back(e);
	invalidateString(o);
	return TCL_OK;
}
extern "C" int Tcl_ListObjReplace(Tcl_Interp* interp, Tcl_Obj* o, Tcl_Size first, Tcl_Size count,
                                  Tcl_Size objc, Tcl_Obj* const objv[])
{
	if (setListFromAny(interp, o) != TCL_OK) return TCL_ERROR;
	Tcl_Size n = Tcl_Size(o->list.size());
	if (first < 0) first = 0;
	if (first > n) first = n;
	if (count < 0) count = 0;
	if (first + count > n) count = n - first;
	for (Tcl_Size k = first; k < first + count; ++k) Tcl_DecrRefCount(o->list[k]);
	o->list.erase(o->list.begin() + first, o->list.begin() + first + count);
	for (Tcl_Size k = 0; k < objc; ++k) Tcl_IncrRefCount(objv[k]);
	o->list.insert(o->list.begin() + first, objv, objv + objc);
	invalidateString(o);
	return TCL_OK;
}

static int setDictFromAny(Tcl_Interp* interp, Tcl_Obj* o)
{
	if (o->type == ObjType::Dict) return TCL_OK;
	if (setListFromAny(interp, o) != TCL_OK) return TCL_ERROR;
	if (o->list.size() % 2) {
		if (interp) error(interp, "missing value to go with key");
		return TCL_ERROR;
	}
	o->type = ObjType::Dict;
	return TCL_OK;
}
extern "C" int Tcl_DictObjGet(Tcl_Interp* interp, Tcl_Obj* d, Tcl_Obj* key, Tcl_Obj** out)
{
	*out = nullptr;
	if (setDictFromAny(interp, d) != TCL_OK) return TCL_ERROR;
	std::string_view k = Tcl_GetString(key);
	for (size_t j = 0; j + 1 < d->list.size(); j += 2) {
		if (k == Tcl_GetString(d->list[j])) { *out = d->list[j + 1]; break; }
	}
	return TCL_OK;
}
extern "C" int Tcl_DictObjPut(Tcl_Interp* interp, Tcl_Obj* d, Tcl_Obj* key, Tcl_Obj* value)
{
	if (setDictFromAny(interp, d) != TCL_OK) return TCL_ERROR;
	std::string_view k = Tcl_GetString(key);
	Tcl_IncrRefCount(value);
	for (size_t j = 0; j + 1 < d->list.size(); j += 2) {
		if (k == Tcl_GetString(d->list[j])) {
			Tcl_DecrRefCount(d->list[j + 1]);
			d->list[j + 1] = value;
			invalidateString(d);
			return TCL_OK;
		}
	}
	Tcl_IncrRefCount(key);
	d->list.push_back(key);
	d->list.push_back(value);
	invalidateString(d);
	return TCL_OK;
}

// ---------------------------------------------------------------------------
// Variaveis
// ---------------------------------------------------------------------------

static std::string normName(std::string_view n)
{
	while (n.starts_with("::")) n.remove_prefix(2);
	return std::string(n);
}

static Frame& curFrame(Tcl_Interp* interp) { return interp->frames.back(); }

// resolve links (global/upvar) e devolve (frame, nome)
// a variavel (ou algum elemento do array com esse nome) existe no frame?
static bool frameHasVar(const Frame& f, const std::string& n)
{
	auto it = f.vars.find(n);
	if (it != f.vars.end() && (it->second.value || !it->second.linkTo.empty())) return true;
	if (n.find('(') != std::string::npos) return false;
	std::string pre = n + "(";
	auto lb = f.vars.lower_bound(pre);
	return lb != f.vars.end() && lb->first.compare(0, pre.size(), pre) == 0;
}

static std::pair<Frame*, std::string> resolveVar(Tcl_Interp* interp, std::string name, int flags)
{
	// "::x" (ou "ns::x") e global mesmo dentro de um proc: decide antes de
	// remover o "::" inicial
	bool qualified = name.find("::") != std::string::npos;
	name = normName(name);
	Frame* f = (flags & TCL_GLOBAL_ONLY) || qualified
	         ? &interp->frames.front() : &curFrame(interp);
	// em 'namespace eval ns {...}' fora de proc: usa ns::x se existir (ou se
	// x nao existir no global), como o Tcl
	if (!qualified && !(flags & TCL_GLOBAL_ONLY) && interp->frames.size() == 1 && !interp->curNs.empty()) {
		std::string cand = interp->curNs + "::" + name;
		if (frameHasVar(*f, cand) || !frameHasVar(*f, name)) name = cand;
	}
	for (int guard = 0; guard < 16; ++guard) {
		auto it = f->vars.find(name);
		if (it != f->vars.end() && !it->second.linkTo.empty()) {
			int fi = it->second.linkFrame;
			name = it->second.linkTo;
			f = &interp->frames[fi];
			continue;
		}
		// elemento de array: segue o vinculo do nome base (variable/upvar/global)
		auto par = name.find('(');
		if (par != std::string::npos && name.back() == ')') {
			auto bt = f->vars.find(name.substr(0, par));
			if (bt != f->vars.end() && !bt->second.linkTo.empty()) {
				int fi = bt->second.linkFrame;
				name = bt->second.linkTo + name.substr(par);
				f = &interp->frames[fi];
				continue;
			}
		}
		break;
	}
	return {f, name};
}

static void callTraces(Tcl_Interp* interp, Var& v, const std::string& name, int which, std::string* errOut)
{
	// Como no Tcl: enquanto um trace de uma variavel executa, os traces dessa
	// mesma variavel ficam desativados (evita recursao infinita).
	static std::set<const Var*> active;
	if (v.traces.empty() || active.count(&v)) return;
	auto traces = v.traces; // copia: callback pode alterar a lista
	const Var* key = &v;
	active.insert(key);
	for (auto& t : traces) {
		if (!(t.flags & which)) continue;
		if (char* msg = t.proc(t.cd, interp, name.c_str(), nullptr, which)) {
			if (errOut) *errOut = msg;
		}
	}
	active.erase(key);
}

static std::string varKey(Tcl_Obj* p1, Tcl_Obj* p2)
{
	std::string k = Tcl_GetString(p1);
	if (p2) { k += '('; k += Tcl_GetString(p2); k += ')'; }
	return k;
}

static Tcl_Obj* setVarImpl(Tcl_Interp* interp, const std::string& rawName, Tcl_Obj* value, int flags)
{
	auto [f, name] = resolveVar(interp, rawName, flags);
	Var& v = f->vars[name];
	Tcl_IncrRefCount(value);
	if (v.value) Tcl_DecrRefCount(v.value);
	v.value = value;
	std::string err;
	callTraces(interp, v, name, TCL_TRACE_WRITES, &err);
	if (!err.empty()) {
		if (flags & TCL_LEAVE_ERR_MSG) error(interp, "can't set \"" + rawName + "\": " + err);
		return nullptr;
	}
	auto it = f->vars.find(name);
	return it != f->vars.end() ? it->second.value : nullptr;
}

static Tcl_Obj* getVarImpl(Tcl_Interp* interp, const std::string& rawName, int flags)
{
	auto [f, name] = resolveVar(interp, rawName, flags);
	auto it = f->vars.find(name);
	if (it == f->vars.end()) {
		if (flags & TCL_LEAVE_ERR_MSG) error(interp, "can't read \"" + rawName + "\": no such variable");
		return nullptr;
	}
	std::string err;
	callTraces(interp, it->second, name, TCL_TRACE_READS, &err);
	it = f->vars.find(name);
	if (!err.empty() || it == f->vars.end() || !it->second.value) {
		if (flags & TCL_LEAVE_ERR_MSG) error(interp, "can't read \"" + rawName + "\": " +
		                                     (err.empty() ? "no such variable" : err));
		return nullptr;
	}
	return it->second.value;
}

extern "C" Tcl_Obj* Tcl_ObjSetVar2(Tcl_Interp* interp, Tcl_Obj* p1, Tcl_Obj* p2, Tcl_Obj* value, int flags)
{
	return setVarImpl(interp, varKey(p1, p2), value, flags);
}
extern "C" Tcl_Obj* Tcl_ObjGetVar2(Tcl_Interp* interp, Tcl_Obj* p1, Tcl_Obj* p2, int flags)
{
	return getVarImpl(interp, varKey(p1, p2), flags);
}
extern "C" int Tcl_UnsetVar(Tcl_Interp* interp, const char* rawName, int flags)
{
	auto [f, name] = resolveVar(interp, rawName, flags);
	auto it = f->vars.find(name);
	if (it == f->vars.end()) return TCL_ERROR;
	Var v = std::move(it->second);
	f->vars.erase(it);
	callTraces(interp, v, name, TCL_TRACE_UNSETS | TCL_TRACE_DESTROYED, nullptr);
	if (v.value) Tcl_DecrRefCount(v.value);
	return TCL_OK;
}
extern "C" int Tcl_TraceVar(Tcl_Interp* interp, const char* rawName, int flags, Tcl_VarTraceProc* proc, ClientData cd)
{
	auto [f, name] = resolveVar(interp, rawName, flags);
	f->vars[name].traces.push_back({flags, proc, cd});
	return TCL_OK;
}
extern "C" void Tcl_UntraceVar(Tcl_Interp* interp, const char* rawName, int flags, Tcl_VarTraceProc* proc, ClientData cd)
{
	auto [f, name] = resolveVar(interp, rawName, flags);
	auto it = f->vars.find(name);
	if (it == f->vars.end()) return;
	auto& tr = it->second.traces;
	tr.erase(std::remove_if(tr.begin(), tr.end(), [&](const Trace& t) {
		return t.proc == proc && t.cd == cd;
	}), tr.end());
}

// ---------------------------------------------------------------------------
// Avaliador de scripts
// ---------------------------------------------------------------------------

static int evalScript(Tcl_Interp* interp, std::string_view script);
static int evalExpr(Tcl_Interp* interp, std::string_view expr, Tcl_Obj** out);

static Command* findCmd(Tcl_Interp* interp, std::string_view rawName)
{
	std::string name = normName(rawName);
	if (!interp->curNs.empty() && !std::string_view(rawName).starts_with("::")) {
		auto it2 = interp->commands.find(interp->curNs + "::" + name);
		if (it2 != interp->commands.end()) return it2->second.get();
	}
	auto it = interp->commands.find(name);
	if (it != interp->commands.end()) return it->second.get();
	// namespace openmsx e o namespace padrao do openMSX
	it = interp->commands.find("openmsx::" + name);
	if (it != interp->commands.end()) return it->second.get();
	return nullptr;
}

static int invoke(Tcl_Interp* interp, std::vector<Tcl_Obj*>& words)
{
	if (words.empty()) return TCL_OK;
	Command* cmd = findCmd(interp, Tcl_GetString(words[0]));
	if (!cmd) return error(interp, std::string("invalid command name \"") + Tcl_GetString(words[0]) + "\"");
	if (++interp->nestLevel > 1000) { --interp->nestLevel; return error(interp, "too many nested evaluations"); }
	setResult(interp, Tcl_NewObj());
	int r;
	if (cmd->builtin) {
		r = cmd->builtin(interp, words);
	} else {
		r = cmd->proc(cmd->cd, interp, int(words.size()), words.data());
	}
	--interp->nestLevel;
	return r;
}

// Parser de palavras com substituicoes
struct Parser {
	Tcl_Interp* interp;
	std::string_view s;
	size_t p = 0;

	bool atEnd() const { return p >= s.size(); }

	int backslash(std::string& out) {
		++p; // '\'
		if (atEnd()) { out += '\\'; return TCL_OK; }
		char c = s[p++];
		switch (c) {
		case 'n': out += '\n'; break;
		case 't': out += '\t'; break;
		case 'r': out += '\r'; break;
		case 'a': out += '\a'; break;
		case 'b': out += '\b'; break;
		case 'f': out += '\f'; break;
		case 'v': out += '\v'; break;
		case '\n': // continuacao de linha
			while (!atEnd() && (s[p] == ' ' || s[p] == '\t')) ++p;
			out += ' ';
			break;
		case 'x': {
			int v = 0, n = 0;
			while (!atEnd() && n < 2 && isxdigit((unsigned char)s[p])) {
				v = v * 16 + (isdigit((unsigned char)s[p]) ? s[p] - '0' : (tolower(s[p]) - 'a' + 10));
				++p; ++n;
			}
			out += char(v);
			break;
		}
		default:
			if (c >= '0' && c <= '7') {
				int v = c - '0', n = 1;
				while (!atEnd() && n < 3 && s[p] >= '0' && s[p] <= '7') { v = v * 8 + (s[p++] - '0'); ++n; }
				out += char(v);
			} else {
				out += c;
			}
		}
		return TCL_OK;
	}

	int command(std::string& out) {
		++p; // '['
		int depth = 1; size_t start = p;
		while (!atEnd() && depth) {
			char c = s[p];
			if (c == '\\') { p += 2; continue; }
			if (c == '[') ++depth;
			else if (c == ']') --depth;
			else if (c == '{') { // pula bloco entre chaves
				int b = 1; ++p;
				while (!atEnd() && b) {
					if (s[p] == '\\') { p += 2; continue; }
					if (s[p] == '{') ++b; else if (s[p] == '}') --b;
					++p;
				}
				continue;
			}
			++p;
		}
		if (depth) return error(interp, "missing close-bracket");
		int r = evalScript(interp, s.substr(start, p - 1 - start));
		if (r != TCL_OK) return r;
		out += strOf(interp->result);
		return TCL_OK;
	}

	int variable(std::string& out) {
		++p; // '$'
		std::string name;
		if (!atEnd() && s[p] == '{') {
			size_t e = s.find('}', p);
			if (e == std::string_view::npos) return error(interp, "missing close-brace for variable name");
			name.assign(s.substr(p + 1, e - p - 1));
			p = e + 1;
		} else {
			while (!atEnd()) {
				char c = s[p];
				if (isalnum((unsigned char)c) || c == '_') { name += c; ++p; }
				else if (c == ':' && p + 1 < s.size() && s[p + 1] == ':') { name += "::"; p += 2; }
				else break;
			}
			if (name.empty()) { out += '$'; return TCL_OK; }
			if (!atEnd() && s[p] == '(') {
				++p;
				std::string idx;
				while (!atEnd() && s[p] != ')') {
					char c = s[p];
					if (c == '$') { if (int r = variable(idx)) return r; }
					else if (c == '[') { if (int r = command(idx)) return r; }
					else if (c == '\\') { if (int r = backslash(idx)) return r; }
					else { idx += c; ++p; }
				}
				if (atEnd()) return error(interp, "missing )");
				++p;
				name += '(' + idx + ')';
			}
		}
		Tcl_Obj* v = getVarImpl(interp, name, TCL_LEAVE_ERR_MSG);
		if (!v) return TCL_ERROR;
		out += strOf(v);
		return TCL_OK;
	}

	// le uma palavra; devolve TCL_OK e preenche 'word'; 'expand' indica {*}
	int word(std::string& word, bool& expand) {
		expand = false;
		if (s.substr(p).starts_with("{*}") && p + 3 < s.size() && !isspace((unsigned char)s[p + 3])) {
			expand = true; p += 3;
		}
		if (s[p] == '{') {
			int depth = 1; size_t start = ++p;
			while (!atEnd() && depth) {
				if (s[p] == '\\') { p += 2; continue; }
				if (s[p] == '{') ++depth; else if (s[p] == '}') --depth;
				++p;
			}
			if (depth) return error(interp, "missing close-brace");
			std::string_view raw = s.substr(start, p - 1 - start);
			// apenas \<newline> e substituido dentro de chaves
			for (size_t k = 0; k < raw.size(); ++k) {
				if (raw[k] == '\\' && k + 1 < raw.size() && raw[k + 1] == '\n') {
					k += 2;
					while (k < raw.size() && (raw[k] == ' ' || raw[k] == '\t')) ++k;
					--k; word += ' ';
				} else {
					word += raw[k];
				}
			}
			return TCL_OK;
		}
		bool quoted = s[p] == '"';
		if (quoted) ++p;
		while (!atEnd()) {
			char c = s[p];
			if (quoted && c == '"') { ++p; return TCL_OK; }
			if (!quoted && (isspace((unsigned char)c) || c == ';')) break;
			// \<newline> fora de aspas separa palavras (como no Tcl)
			if (!quoted && c == '\\' && p + 1 < s.size() && s[p + 1] == '\n') break;
			if (c == '\\') { if (int r = backslash(word)) return r; }
			else if (c == '$') { if (int r = variable(word)) return r; }
			else if (c == '[') { if (int r = command(word)) return r; }
			else { word += c; ++p; }
		}
		if (quoted) return error(interp, "missing \"");
		return TCL_OK;
	}
};

static int evalScript(Tcl_Interp* interp, std::string_view script)
{
	Parser ps{interp, script};
	setResult(interp, Tcl_NewObj());
	while (true) {
		// pula espacos, separadores e comentarios
		while (!ps.atEnd()) {
			char c = script[ps.p];
			if (isspace((unsigned char)c) || c == ';') { ++ps.p; continue; }
			if (c == '#') {
				while (!ps.atEnd() && script[ps.p] != '\n') {
					if (script[ps.p] == '\\') ++ps.p;
					++ps.p;
				}
				continue;
			}
			break;
		}
		if (ps.atEnd()) return TCL_OK;

		std::vector<Tcl_Obj*> words;
		auto release = [&] { for (auto* w : words) Tcl_DecrRefCount(w); };
		while (!ps.atEnd()) {
			char c = script[ps.p];
			if (c == '\n' || c == ';') { ++ps.p; break; }
			if (isspace((unsigned char)c)) { ++ps.p; continue; }
			if (c == '\\' && ps.p + 1 < script.size() && script[ps.p + 1] == '\n') { ps.p += 2; continue; }
			std::string w; bool expand;
			if (int r = ps.word(w, expand)) { release(); return r; }
			if (expand) {
				std::vector<std::string> parts;
				std::string err;
				if (!splitList(w, parts, &err)) { release(); return error(interp, err); }
				for (auto& part : parts) {
					auto* o = Tcl_NewStringObj(part.data(), Tcl_Size(part.size()));
					Tcl_IncrRefCount(o); words.push_back(o);
				}
			} else {
				auto* o = Tcl_NewStringObj(w.data(), Tcl_Size(w.size()));
				Tcl_IncrRefCount(o); words.push_back(o);
			}
		}
		int r = invoke(interp, words);
		release();
		if (r != TCL_OK) return r;
	}
}

// ---------------------------------------------------------------------------
// expr
// ---------------------------------------------------------------------------

struct Value {
	enum Kind { I, D, S } k = I;
	int64_t i = 0; double d = 0; std::string s;
	static Value fromString(std::string str) {
		Value v; int64_t iv; double dv;
		if (parseInt(str, iv)) { v.k = I; v.i = iv; }
		else if (parseDouble(str, dv)) { v.k = D; v.d = dv; }
		else { v.k = S; v.s = std::move(str); }
		return v;
	}
	bool isNum() const { return k != S; }
	double asD() const { return k == I ? double(i) : d; }
	std::string str() const {
		if (k == I) return std::to_string(i);
		if (k == D) return formatDouble(d);
		return s;
	}
};

struct ExprParser {
	Tcl_Interp* interp;
	std::string_view s;
	size_t p = 0;
	int rc = TCL_OK;
	int skip = 0; // >0: ramo nao avaliado de && || ?: (sem substituicoes nem erros)

	void ws() { while (p < s.size() && isspace((unsigned char)s[p])) ++p; }
	bool fail(std::string_view msg) { if (skip) return false; if (rc == TCL_OK) { rc = TCL_ERROR; error(interp, msg); } return false; }

	// pula sem avaliar: [..], {..}, ".." e $var
	void skipBraces() {
		int d = 0;
		for (; p < s.size(); ++p) {
			if (s[p] == '\\') { ++p; continue; }
			if (s[p] == '{') ++d;
			else if (s[p] == '}' && --d == 0) { ++p; return; }
		}
	}
	void skipBrackets() {
		int d = 0;
		while (p < s.size()) {
			char c = s[p];
			if (c == '\\') { p += 2; continue; }
			if (c == '{') { skipBraces(); continue; }
			if (c == '"' && d > 0) { skipQuoted(); continue; }
			if (c == '[') ++d;
			else if (c == ']' && --d == 0) { ++p; return; }
			++p;
		}
	}
	void skipQuoted() {
		++p;
		while (p < s.size() && s[p] != '"') {
			if (s[p] == '\\') { p += 2; continue; }
			if (s[p] == '[') { skipBrackets(); continue; }
			++p;
		}
		if (p < s.size()) ++p;
	}
	void skipVar() {
		++p; // '$'
		if (p < s.size() && s[p] == '{') { skipBraces(); return; }
		while (p < s.size()) {
			char c = s[p];
			if (isalnum((unsigned char)c) || c == '_') ++p;
			else if (c == ':' && p + 1 < s.size() && s[p + 1] == ':') p += 2;
			else break;
		}
		if (p < s.size() && s[p] == '(') {
			int d = 0;
			while (p < s.size()) {
				char c = s[p];
				if (c == '[') { skipBrackets(); continue; }
				if (c == '(') ++d;
				else if (c == ')' && --d == 0) { ++p; return; }
				++p;
			}
		}
	}
	bool match(std::string_view op) {
		ws();
		if (s.substr(p).starts_with(op)) {
			// evita confundir '&' com '&&', '<' com '<<' etc.
			if (op.size() == 1 && p + 1 < s.size()) {
				char n = s[p + 1];
				if ((op == "&" && n == '&') || (op == "|" && n == '|') ||
				    (op == "<" && (n == '<' || n == '=')) || (op == ">" && (n == '>' || n == '=')) ||
				    (op == "*" && n == '*') || (op == "!" && n == '='))
					return false;
			}
			p += op.size(); return true;
		}
		return false;
	}
	bool matchWord(std::string_view w) {
		ws();
		if (s.substr(p).starts_with(w) && (p + w.size() >= s.size() || !isalnum((unsigned char)s[p + w.size()]))) {
			p += w.size(); return true;
		}
		return false;
	}

	bool truth(const Value& v) {
		if (v.k == Value::I) return v.i != 0;
		if (v.k == Value::D) return v.d != 0.0;
		bool b;
		if (parseBool(v.s, b)) return b;
		fail("expected boolean value but got \"" + v.s + "\"");
		return false;
	}

	Value ternary() {
		Value c = lor();
		if (rc) return c;
		if (match("?")) {
			bool t = truth(c);
			if (!t) ++skip;
			Value a = ternary();
			if (!t) --skip;
			if (!match(":")) { fail("missing ':' in ternary"); return a; }
			if (t) ++skip;
			Value b = ternary();
			if (t) --skip;
			return t ? a : b;
		}
		return c;
	}
	Value lor() {
		Value a = land();
		while (!rc && match("||")) {
			bool ta = truth(a);
			if (ta) ++skip;
			Value b = land();
			if (ta) --skip;
			Value r; r.i = ta ? 1 : truth(b); a = r;
		}
		return a;
	}
	Value land() {
		Value a = bor();
		while (!rc && match("&&")) {
			bool ta = truth(a);
			if (!ta) ++skip;
			Value b = bor();
			if (!ta) --skip;
			Value r; r.i = ta ? truth(b) : 0; a = r;
		}
		return a;
	}
	Value bor() {
		Value a = bxor();
		while (!rc && match("|")) { Value b = bxor(); a.i = a.i | b.i; a.k = Value::I; }
		return a;
	}
	Value bxor() {
		Value a = band();
		while (!rc && match("^")) { Value b = band(); a.i = a.i ^ b.i; a.k = Value::I; }
		return a;
	}
	Value band() {
		Value a = equality();
		while (!rc && match("&")) { Value b = equality(); a.i = a.i & b.i; a.k = Value::I; }
		return a;
	}
	static int cmp(const Value& a, const Value& b) {
		if (a.isNum() && b.isNum()) {
			if (a.k == Value::I && b.k == Value::I) return a.i < b.i ? -1 : a.i > b.i;
			double x = a.asD(), y = b.asD(); return x < y ? -1 : x > y;
		}
		int c = a.str().compare(b.str());
		return c < 0 ? -1 : c > 0;
	}
	Value equality() {
		Value a = relational();
		while (!rc) {
			Value r;
			if (match("==")) { Value b = relational(); r.i = cmp(a, b) == 0; }
			else if (match("!=")) { Value b = relational(); r.i = cmp(a, b) != 0; }
			else if (matchWord("eq")) { Value b = relational(); r.i = a.str() == b.str(); }
			else if (matchWord("ne")) { Value b = relational(); r.i = a.str() != b.str(); }
			else break;
			a = r;
		}
		return a;
	}
	Value relational() {
		Value a = shift();
		while (!rc) {
			Value r;
			if (match("<=")) { Value b = shift(); r.i = cmp(a, b) <= 0; }
			else if (match(">=")) { Value b = shift(); r.i = cmp(a, b) >= 0; }
			else if (match("<")) { Value b = shift(); r.i = cmp(a, b) < 0; }
			else if (match(">")) { Value b = shift(); r.i = cmp(a, b) > 0; }
			else break;
			a = r;
		}
		return a;
	}
	Value shift() {
		Value a = additive();
		while (!rc) {
			if (match("<<")) { Value b = additive(); a.i = a.i << b.i; a.k = Value::I; }
			else if (match(">>")) { Value b = additive(); a.i = a.i >> b.i; a.k = Value::I; }
			else break;
		}
		return a;
	}
	bool needNum(const Value& v) {
		if (!v.isNum()) return fail("can't use non-numeric string \"" + v.s + "\" as operand");
		return true;
	}
	Value arith(const Value& a, const Value& b, char op) {
		Value r;
		if (!needNum(a) || !needNum(b)) return r;
		if (a.k == Value::I && b.k == Value::I) {
			r.k = Value::I;
			switch (op) {
			case '+': r.i = a.i + b.i; break;
			case '-': r.i = a.i - b.i; break;
			case '*': r.i = a.i * b.i; break;
			case '/': if (!b.i) { fail("divide by zero"); break; }
			          r.i = a.i / b.i; if ((a.i % b.i) && ((a.i < 0) != (b.i < 0))) --r.i; break;
			case '%': if (!b.i) { fail("divide by zero"); break; }
			          r.i = a.i % b.i; if (r.i && ((r.i < 0) != (b.i < 0))) r.i += b.i; break;
			}
		} else {
			r.k = Value::D;
			double x = a.asD(), y = b.asD();
			switch (op) {
			case '+': r.d = x + y; break;
			case '-': r.d = x - y; break;
			case '*': r.d = x * y; break;
			case '/': r.d = x / y; break;
			case '%': r.d = std::fmod(x, y); break;
			}
		}
		return r;
	}
	Value additive() {
		Value a = multiplicative();
		while (!rc) {
			if (match("+")) { Value b = multiplicative(); a = arith(a, b, '+'); }
			else if (match("-")) { Value b = multiplicative(); a = arith(a, b, '-'); }
			else break;
		}
		return a;
	}
	Value multiplicative() {
		Value a = power();
		while (!rc) {
			if (match("*")) { Value b = power(); a = arith(a, b, '*'); }
			else if (match("/")) { Value b = power(); a = arith(a, b, '/'); }
			else if (match("%")) { Value b = power(); a = arith(a, b, '%'); }
			else break;
		}
		return a;
	}
	Value power() {
		Value a = unary();
		if (!rc && match("**")) {
			Value b = power();
			if (!needNum(a) || !needNum(b)) return a;
			Value r;
			if (a.k == Value::I && b.k == Value::I && b.i >= 0) {
				r.k = Value::I; r.i = 1; for (int64_t k = 0; k < b.i; ++k) r.i *= a.i;
			} else { r.k = Value::D; r.d = std::pow(a.asD(), b.asD()); }
			return r;
		}
		return a;
	}
	Value unary() {
		ws();
		if (match("-")) { Value v = unary(); if (needNum(v)) { if (v.k == Value::I) v.i = -v.i; else v.d = -v.d; } return v; }
		if (match("+")) { return unary(); }
		if (match("!")) { Value v = unary(); Value r; r.i = !truth(v); return r; }
		if (match("~")) { Value v = unary(); v.i = ~v.i; v.k = Value::I; return v; }
		return primary();
	}
	Value call(const std::string& fn, std::vector<Value>& args) {
		Value r;
		auto a0 = [&]() -> double { return args.empty() ? 0.0 : args[0].asD(); };
		if (fn == "abs") { r = args.at(0); if (r.k == Value::I) r.i = std::llabs(r.i); else r.d = std::fabs(r.d); }
		else if (fn == "int" || fn == "wide" || fn == "entier") { r.k = Value::I; r.i = int64_t(a0()); if (!args.empty() && args[0].k == Value::I) r.i = args[0].i; }
		else if (fn == "double") { r.k = Value::D; r.d = a0(); }
		else if (fn == "round") { r.k = Value::I; r.i = int64_t(std::llround(a0())); }
		else if (fn == "floor") { r.k = Value::D; r.d = std::floor(a0()); }
		else if (fn == "ceil") { r.k = Value::D; r.d = std::ceil(a0()); }
		else if (fn == "sqrt") { r.k = Value::D; r.d = std::sqrt(a0()); }
		else if (fn == "bool") { r.k = Value::I; r.i = args.empty() ? 0 : truth(args[0]); }
		else if (fn == "rand") { r.k = Value::D; r.d = double(std::rand()) / (double(RAND_MAX) + 1.0); }
		else if (fn == "srand") { std::srand(unsigned(args.empty() ? 0 : args[0].asD())); r.k = Value::D; r.d = double(std::rand()) / (double(RAND_MAX) + 1.0); }
		else if (fn == "pow") { r.k = Value::D; r.d = std::pow(a0(), args.size() > 1 ? args[1].asD() : 1.0); }
		else if (fn == "fmod") { r.k = Value::D; r.d = std::fmod(a0(), args.size() > 1 ? args[1].asD() : 1.0); }
		else if (fn == "atan2") { r.k = Value::D; r.d = std::atan2(a0(), args.size() > 1 ? args[1].asD() : 1.0); }
		else if (fn == "hypot") { r.k = Value::D; r.d = std::hypot(a0(), args.size() > 1 ? args[1].asD() : 0.0); }
		else if (fn == "exp") { r.k = Value::D; r.d = std::exp(a0()); }
		else if (fn == "log") { r.k = Value::D; r.d = std::log(a0()); }
		else if (fn == "log10") { r.k = Value::D; r.d = std::log10(a0()); }
		else if (fn == "sin") { r.k = Value::D; r.d = std::sin(a0()); }
		else if (fn == "cos") { r.k = Value::D; r.d = std::cos(a0()); }
		else if (fn == "tan") { r.k = Value::D; r.d = std::tan(a0()); }
		else if (fn == "atan") { r.k = Value::D; r.d = std::atan(a0()); }
		else if (fn == "asin") { r.k = Value::D; r.d = std::asin(a0()); }
		else if (fn == "acos") { r.k = Value::D; r.d = std::acos(a0()); }
		else if (fn == "isqrt") { r.k = Value::I; r.i = int64_t(std::sqrt(a0())); }
		else if (fn == "min" || fn == "max") {
			if (args.empty()) { fail("too few arguments"); return r; }
			r = args[0];
			for (auto& v : args) if ((fn == "min") ? cmp(v, r) < 0 : cmp(v, r) > 0) r = v;
		}
		else fail("invalid function \"" + fn + "\"");
		return r;
	}
	Value primary() {
		ws();
		if (p >= s.size()) { fail("missing operand"); return {}; }
		char c = s[p];
		if (c == '(') {
			++p; Value v = ternary();
			if (!match(")")) fail("missing close parenthesis");
			return v;
		}
		if (skip && (c == '$' || c == '[' || c == '"' || c == '{')) {
			if (c == '$') skipVar(); else if (c == '[') skipBrackets(); else if (c == '"') skipQuoted(); else skipBraces();
			Value v; v.i = 0; return v;
		}
		if (c == '$' || c == '[' || c == '"' || c == '{') {
			std::string w;
			Parser ps{interp, s, p};
			int r;
			if (c == '$') r = ps.variable(w);
			else if (c == '[') r = ps.command(w);
			else { bool e; r = ps.word(w, e); }
			p = ps.p;
			if (r) { rc = r; return {}; }
			return Value::fromString(std::move(w));
		}
		if (isdigit((unsigned char)c) || c == '.') {
			size_t start = p;
			if (c == '0' && p + 1 < s.size() && strchr("xXbBoO", s[p + 1])) {
				p += 2; while (p < s.size() && isxdigit((unsigned char)s[p])) ++p;
			} else {
				while (p < s.size() && (isdigit((unsigned char)s[p]) || s[p] == '.')) ++p;
				if (p < s.size() && (s[p] == 'e' || s[p] == 'E')) {
					++p; if (p < s.size() && (s[p] == '+' || s[p] == '-')) ++p;
					while (p < s.size() && isdigit((unsigned char)s[p])) ++p;
				}
			}
			return Value::fromString(std::string(s.substr(start, p - start)));
		}
		if (isalpha((unsigned char)c)) {
			size_t start = p;
			while (p < s.size() && (isalnum((unsigned char)s[p]) || s[p] == '_')) ++p;
			std::string id(s.substr(start, p - start));
			ws();
			if (p < s.size() && s[p] == '(') {
				++p;
				std::vector<Value> args;
				ws();
				if (p < s.size() && s[p] == ')') { ++p; }
				else {
					while (!rc) {
						args.push_back(ternary());
						if (match(",")) continue;
						if (!match(")")) fail("missing close parenthesis");
						break;
					}
				}
				return call(id, args);
			}
			bool b;
			if (parseBool(id, b)) { Value v; v.i = b; return v; }
			Value v; v.k = Value::S; v.s = id; return v;
		}
		fail(std::string("syntax error in expression \"") + std::string(s) + "\"");
		return {};
	}
};

static int evalExpr(Tcl_Interp* interp, std::string_view expr, Tcl_Obj** out)
{
	ExprParser ep{interp, expr};
	Value v = ep.ternary();
	if (ep.rc) return ep.rc;
	ep.ws();
	if (ep.p != expr.size()) return error(interp, "syntax error in expression \"" + std::string(expr) + "\"");
	if (v.k == Value::I) *out = Tcl_NewWideIntObj(v.i);
	else if (v.k == Value::D) *out = Tcl_NewDoubleObj(v.d);
	else *out = Tcl_NewStringObj(v.s.data(), Tcl_Size(v.s.size()));
	return TCL_OK;
}

// ---------------------------------------------------------------------------
// API publica do interpretador
// ---------------------------------------------------------------------------

static void registerBuiltins(Tcl_Interp* interp);

extern "C" Tcl_Interp* Tcl_CreateInterp()
{
	auto* interp = new Tcl_Interp();
	interp->frames.emplace_back();
	setResult(interp, Tcl_NewObj());
	registerBuiltins(interp);
	return interp;
}
extern "C" void Tcl_DeleteInterp(Tcl_Interp* interp)
{
	if (interp->deleted) return;
	interp->deleted = true;
	for (auto& [n, c] : interp->commands) if (c->deleteProc) c->deleteProc(c->cd);
	interp->commands.clear();
	for (auto& f : interp->frames) for (auto& [n, v] : f.vars) if (v.value) Tcl_DecrRefCount(v.value);
	interp->frames.clear();
}
extern "C" int Tcl_InterpDeleted(Tcl_Interp* interp) { return interp->deleted; }
extern "C" int Tcl_Init(Tcl_Interp*) { return TCL_OK; }
extern "C" void Tcl_Preserve(ClientData) {}
extern "C" void Tcl_Release(ClientData) {}
extern "C" void Tcl_Finalize() {}
extern "C" void Tcl_FindExecutable(const char*) {}
extern "C" int Tcl_SetSystemEncoding(Tcl_Interp*, const char*) { return TCL_OK; }

extern "C" Tcl_Command Tcl_CreateObjCommand(Tcl_Interp* interp, const char* name, Tcl_ObjCmdProc* proc,
                                            ClientData cd, Tcl_CmdDeleteProc* del)
{
	auto c = std::make_unique<Command>();
	c->name = normName(name); c->proc = proc; c->cd = cd; c->deleteProc = del;
	auto* raw = c.get();
	interp->commands[c->name] = std::move(c);
	return reinterpret_cast<Tcl_Command>(raw);
}
extern "C" int Tcl_DeleteCommandFromToken(Tcl_Interp* interp, Tcl_Command token)
{
	auto* c = reinterpret_cast<Command*>(token);
	for (auto it = interp->commands.begin(); it != interp->commands.end(); ++it) {
		if (it->second.get() == c) {
			if (c->deleteProc) c->deleteProc(c->cd);
			interp->commands.erase(it);
			return 0;
		}
	}
	return -1;
}
extern "C" Tcl_Command Tcl_FindCommand(Tcl_Interp* interp, const char* name, Tcl_Namespace*, int)
{
	return reinterpret_cast<Tcl_Command>(findCmd(interp, name));
}

extern "C" int Tcl_Eval(Tcl_Interp* interp, const char* script)
{
	int r = evalScript(interp, script);
	if (r == TCL_RETURN) r = TCL_OK;
	if (r == TCL_BREAK) return error(interp, "invoked \"break\" outside of a loop");
	if (r == TCL_CONTINUE) return error(interp, "invoked \"continue\" outside of a loop");
	return r;
}
extern "C" int Tcl_EvalObjEx(Tcl_Interp* interp, Tcl_Obj* obj, int)
{
	Tcl_IncrRefCount(obj);
	int r;
	if (obj->type == ObjType::List) {
		// lista pura: cada elemento e uma palavra (sem substituicoes)
		std::vector<Tcl_Obj*> words;
		for (auto* e : obj->list) { Tcl_IncrRefCount(e); words.push_back(e); }
		r = invoke(interp, words);
		for (auto* w : words) Tcl_DecrRefCount(w);
	} else {
		std::string script = Tcl_GetString(obj);
		r = Tcl_Eval(interp, script.c_str());
	}
	Tcl_DecrRefCount(obj);
	return r;
}
extern "C" int Tcl_EvalFile(Tcl_Interp* interp, const char* fileName)
{
	std::ifstream f(fileName, std::ios::binary);
	if (!f) return error(interp, std::string("couldn't read file \"") + fileName + "\"");
	std::stringstream ss; ss << f.rdbuf();
	return Tcl_Eval(interp, ss.str().c_str());
}
extern "C" int Tcl_ExprObj(Tcl_Interp* interp, Tcl_Obj* obj, Tcl_Obj** out)
{
	std::string e = Tcl_GetString(obj);
	Tcl_Obj* r;
	if (int rc = evalExpr(interp, e, &r)) return rc;
	Tcl_IncrRefCount(r);   // como no Tcl real: o chamador recebe uma referencia
	*out = r;
	return TCL_OK;
}
extern "C" int Tcl_ExprBooleanObj(Tcl_Interp* interp, Tcl_Obj* obj, int* out)
{
	Tcl_Obj* r;
	if (int rc = Tcl_ExprObj(interp, obj, &r)) return rc;
	int res = Tcl_GetBooleanFromObj(interp, r, out);
	Tcl_DecrRefCount(r);
	return res;
}
extern "C" int Tcl_CommandComplete(const char* cmd)
{
	int brace = 0, bracket = 0; bool quote = false;
	for (const char* c = cmd; *c; ++c) {
		if (*c == '\\' && c[1]) { ++c; continue; }
		if (quote) { if (*c == '"') quote = false; continue; }
		if (brace) { if (*c == '{') ++brace; else if (*c == '}') --brace; continue; }
		switch (*c) {
		case '"': quote = true; break;
		case '{': ++brace; break;
		case '[': ++bracket; break;
		case ']': if (bracket) --bracket; break;
		}
	}
	return !quote && !brace && !bracket;
}

extern "C" Tcl_Obj* Tcl_GetObjResult(Tcl_Interp* interp) { return interp->result; }
extern "C" void Tcl_SetObjResult(Tcl_Interp* interp, Tcl_Obj* o) { setResult(interp, o); }
extern "C" const char* Tcl_GetStringResult(Tcl_Interp* interp) { return Tcl_GetString(interp->result); }
extern "C" void Tcl_WrongNumArgs(Tcl_Interp* interp, Tcl_Size objc, Tcl_Obj* const objv[], const char* msg)
{
	std::string s = "wrong # args: should be \"";
	for (Tcl_Size k = 0; k < objc; ++k) { if (k) s += ' '; s += Tcl_GetString(objv[k]); }
	if (msg && *msg) { if (objc) s += ' '; s += msg; }
	s += '"';
	setResultStr(interp, s);
}

// eventos e canais: no-ops
extern "C" int Tcl_DoOneEvent(int) { return 0; }
extern "C" void Tcl_ServiceAll() {}

struct Tcl_Channel_ { const Tcl_ChannelType* type; ClientData cd; };
static Tcl_Channel stdoutChannel = nullptr;
extern "C" Tcl_Channel Tcl_CreateChannel(const Tcl_ChannelType* type, const char*, ClientData cd, int)
{
	return new Tcl_Channel_{type, cd};
}
extern "C" int Tcl_SetChannelOption(Tcl_Interp*, Tcl_Channel, const char*, const char*) { return TCL_OK; }
extern "C" void Tcl_SetStdChannel(Tcl_Channel ch, int type) { if (type == TCL_STDOUT) stdoutChannel = ch; }

static void writeStdout(std::string_view text)
{
	if (stdoutChannel && stdoutChannel->type->outputProc) {
		int err = 0;
		stdoutChannel->type->outputProc(stdoutChannel->cd, text.data(), int(text.size()), &err);
	} else {
		fwrite(text.data(), 1, text.size(), stdout);
	}
}

// parser: so o suficiente para nao quebrar o realce de sintaxe
extern "C" int Tcl_ParseCommand(Tcl_Interp*, const char* start, Tcl_Size numBytes, int, Tcl_Parse* p)
{
	memset(p, 0, sizeof(*p));
	p->string = start;
	p->end = start + (numBytes < 0 ? strlen(start) : size_t(numBytes));
	p->commandStart = start;
	p->commandSize = p->end - start;
	p->tokenPtr = p->staticTokens;
	p->tokensAvailable = NUM_STATIC_TOKENS;
	p->term = p->end;
	return TCL_OK;
}
extern "C" int Tcl_ParseExpr(Tcl_Interp* interp, const char* start, Tcl_Size numBytes, Tcl_Parse* p)
{
	return Tcl_ParseCommand(interp, start, numBytes, 0, p);
}
extern "C" void Tcl_FreeParse(Tcl_Parse*) {}

// ---------------------------------------------------------------------------
// Comandos internos
// ---------------------------------------------------------------------------

using Words = std::vector<Tcl_Obj*>;
static std::string_view S(Tcl_Obj* o) { return strOf(o); }

static int wrongArgs(Tcl_Interp* interp, Words& w, const char* usage)
{
	return error(interp, std::string("wrong # args: should be \"") + std::string(S(w[0])) + " " + usage + "\"");
}

struct ProcDef { std::vector<std::pair<std::string, std::optional<std::string>>> args; bool varargs = false; std::string body; };
static std::map<std::string, std::shared_ptr<ProcDef>> g_procs; // para info procs/args/body
static std::map<std::string, std::vector<std::string>> g_exports; // namespace export

static void def(Tcl_Interp* interp, const char* name, std::function<int(Tcl_Interp*, Words&)> fn)
{
	auto c = std::make_unique<Command>();
	c->name = name; c->builtin = std::move(fn);
	interp->commands[name] = std::move(c);
}

static int loopBody(Tcl_Interp* interp, std::string_view body, bool& stop)
{
	int r = evalScript(interp, body);
	stop = false;
	if (r == TCL_BREAK) { stop = true; return TCL_OK; }
	if (r == TCL_CONTINUE) return TCL_OK;
	if (r != TCL_OK) stop = true;
	return r;
}

static int exprBool(Tcl_Interp* interp, std::string_view e, bool& b)
{
	Tcl_Obj* r;
	if (int rc = evalExpr(interp, e, &r)) return rc;
	Tcl_IncrRefCount(r);
	int i;
	int rc = Tcl_GetBooleanFromObj(interp, r, &i);
	Tcl_DecrRefCount(r);
	b = i;
	return rc;
}

static bool globMatch(const char* pat, const char* str)
{
	while (*pat) {
		if (*pat == '*') {
			++pat;
			if (!*pat) return true;
			for (; *str; ++str) if (globMatch(pat, str)) return true;
			return globMatch(pat, str);
		}
		if (!*str) return false;
		if (*pat == '?') { ++pat; ++str; continue; }
		if (*pat == '[') {
			++pat; bool ok = false;
			while (*pat && *pat != ']') {
				char lo = *pat, hi = lo;
				if (pat[1] == '-' && pat[2] && pat[2] != ']') { hi = pat[2]; pat += 2; }
				if (*str >= lo && *str <= hi) ok = true;
				++pat;
			}
			if (*pat) ++pat;
			if (!ok) return false;
			++str; continue;
		}
		if (*pat == '\\' && pat[1]) ++pat;
		if (*pat != *str) return false;
		++pat; ++str;
	}
	return !*str;
}

static void registerExtra(Tcl_Interp* interp);
static void registerBuiltins(Tcl_Interp* interp)
{
	def(interp, "set", [](Tcl_Interp* ip, Words& w) {
		if (w.size() == 2) {
			Tcl_Obj* v = getVarImpl(ip, std::string(S(w[1])), TCL_LEAVE_ERR_MSG);
			if (!v) return TCL_ERROR;
			setResult(ip, v); return TCL_OK;
		}
		if (w.size() != 3) return wrongArgs(ip, w, "varName ?newValue?");
		Tcl_Obj* v = setVarImpl(ip, std::string(S(w[1])), w[2], TCL_LEAVE_ERR_MSG);
		if (!v) return TCL_ERROR;
		setResult(ip, v); return TCL_OK;
	});
	def(interp, "unset", [](Tcl_Interp* ip, Words& w) {
		for (size_t k = 1; k < w.size(); ++k) {
			if (S(w[k]) == "-nocomplain") continue;
			Tcl_UnsetVar(ip, Tcl_GetString(w[k]), 0);
		}
		return TCL_OK;
	});
	def(interp, "incr", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2 || w.size() > 3) return wrongArgs(ip, w, "varName ?increment?");
		Tcl_WideInt inc = 1, cur = 0;
		if (w.size() == 3 && Tcl_GetWideIntFromObj(ip, w[2], &inc)) return TCL_ERROR;
		std::string name(S(w[1]));
		if (Tcl_Obj* v = getVarImpl(ip, name, 0)) {
			if (Tcl_GetWideIntFromObj(ip, v, &cur)) return TCL_ERROR;
		}
		Tcl_Obj* v = setVarImpl(ip, name, Tcl_NewWideIntObj(cur + inc), TCL_LEAVE_ERR_MSG);
		if (!v) return TCL_ERROR;
		setResult(ip, v); return TCL_OK;
	});
	def(interp, "append", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2) return wrongArgs(ip, w, "varName ?value ...?");
		std::string name(S(w[1])), val;
		if (Tcl_Obj* v = getVarImpl(ip, name, 0)) val = S(v);
		for (size_t k = 2; k < w.size(); ++k) val += S(w[k]);
		Tcl_Obj* v = setVarImpl(ip, name, Tcl_NewStringObj(val.data(), Tcl_Size(val.size())), TCL_LEAVE_ERR_MSG);
		if (!v) return TCL_ERROR;
		setResult(ip, v); return TCL_OK;
	});
	def(interp, "puts", [](Tcl_Interp* ip, Words& w) {
		bool nonl = false; size_t k = 1;
		if (k < w.size() && S(w[k]) == "-nonewline") { nonl = true; ++k; }
		if (w.size() - k == 2) ++k; // ignora o canal
		if (k >= w.size()) return wrongArgs(ip, w, "?-nonewline? ?channelId? string");
		std::string t(S(w[k]));
		if (!nonl) t += '\n';
		writeStdout(t);
		return TCL_OK;
	});
	def(interp, "list", [](Tcl_Interp* ip, Words& w) {
		setResult(ip, Tcl_NewListObj(Tcl_Size(w.size() - 1), w.data() + 1)); return TCL_OK;
	});
	def(interp, "llength", [](Tcl_Interp* ip, Words& w) {
		if (w.size() != 2) return wrongArgs(ip, w, "list");
		Tcl_Size n; if (Tcl_ListObjLength(ip, w[1], &n)) return TCL_ERROR;
		setResult(ip, Tcl_NewWideIntObj(n)); return TCL_OK;
	});
	def(interp, "lindex", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2) return wrongArgs(ip, w, "list ?index ...?");
		Tcl_Obj* cur = w[1];
		for (size_t k = 2; k < w.size(); ++k) {
			Tcl_Size n; if (Tcl_ListObjLength(ip, cur, &n)) return TCL_ERROR;
			std::string_view is = S(w[k]);
			Tcl_WideInt idx;
			if (is.starts_with("end")) {
				idx = n - 1;
				if (is.size() > 3) { int64_t off; if (!parseInt(is.substr(3), off)) return error(ip, "bad index"); idx += off; }
			} else if (Tcl_GetWideIntFromObj(ip, w[k], &idx)) return TCL_ERROR;
			Tcl_Obj* e; Tcl_ListObjIndex(ip, cur, idx, &e);
			if (!e) { setResult(ip, Tcl_NewObj()); return TCL_OK; }
			cur = e;
		}
		setResult(ip, cur); return TCL_OK;
	});
	def(interp, "lrange", [](Tcl_Interp* ip, Words& w) {
		if (w.size() != 4) return wrongArgs(ip, w, "list first last");
		Tcl_Size n; if (Tcl_ListObjLength(ip, w[1], &n)) return TCL_ERROR;
		auto idx = [&](Tcl_Obj* o, Tcl_WideInt& out) {
			std::string_view s = S(o);
			if (s.starts_with("end")) { out = n - 1; int64_t off = 0; if (s.size() > 3) parseInt(s.substr(3), off); out += off; return TCL_OK; }
			return Tcl_GetWideIntFromObj(ip, o, &out);
		};
		Tcl_WideInt a, b;
		if (idx(w[2], a) || idx(w[3], b)) return TCL_ERROR;
		a = std::max<Tcl_WideInt>(a, 0); b = std::min<Tcl_WideInt>(b, n - 1);
		auto* r = Tcl_NewListObj(0, nullptr);
		for (Tcl_WideInt k = a; k <= b; ++k) Tcl_ListObjAppendElement(ip, r, w[1]->list[k]);
		setResult(ip, r); return TCL_OK;
	});
	def(interp, "lappend", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2) return wrongArgs(ip, w, "varName ?value ...?");
		std::string name(S(w[1]));
		Tcl_Obj* v = getVarImpl(ip, name, 0);
		Tcl_Obj* l = v ? Tcl_DuplicateObj(v) : Tcl_NewListObj(0, nullptr);
		Tcl_IncrRefCount(l);
		for (size_t k = 2; k < w.size(); ++k) {
			if (Tcl_ListObjAppendElement(ip, l, w[k])) { Tcl_DecrRefCount(l); return TCL_ERROR; }
		}
		Tcl_Obj* res = setVarImpl(ip, name, l, TCL_LEAVE_ERR_MSG);
		Tcl_DecrRefCount(l);
		if (!res) return TCL_ERROR;
		setResult(ip, res); return TCL_OK;
	});
	def(interp, "lsearch", [](Tcl_Interp* ip, Words& w) {
		// -exact -glob -regexp -all -inline -not -nocase -start N -index N -integer
		enum { GLOB, EXACT, REGEXP } mode = GLOB;
		bool all = false, inl = false, neg = false, nocase = false, integer = false;
		Tcl_WideInt start = 0; int index = -1; size_t k = 1;
		while (k + 2 < w.size()) {
			std::string_view o = S(w[k]);
			if (!o.starts_with("-")) break;
			if (o == "-exact") mode = EXACT; else if (o == "-glob") mode = GLOB; else if (o == "-regexp") mode = REGEXP;
			else if (o == "-all") all = true; else if (o == "-inline") inl = true; else if (o == "-not") neg = true;
			else if (o == "-nocase") nocase = true; else if (o == "-integer") { integer = true; mode = EXACT; }
			else if (o == "-ascii" || o == "-dictionary" || o == "-sorted" || o == "-increasing" || o == "-decreasing" || o == "-real") {}
			else if (o == "-start" && k + 1 < w.size()) { ++k; if (Tcl_GetWideIntFromObj(ip, w[k], &start)) return TCL_ERROR; }
			else if (o == "-index" && k + 1 < w.size()) { ++k; int64_t v; if (!parseInt(S(w[k]), v)) return error(ip, "bad index"); index = int(v); }
			else if (o == "--") { ++k; break; }
			else return error(ip, "bad option \"" + std::string(o) + "\"");
			++k;
		}
		if (w.size() - k != 2) return wrongArgs(ip, w, "?options? list pattern");
		Tcl_Size n; if (Tcl_ListObjLength(ip, w[k], &n)) return TCL_ERROR;
		std::string pat(S(w[k + 1]));
		auto low = [](std::string x) { for (auto& c : x) c = char(tolower((unsigned char)c)); return x; };
		if (nocase) pat = low(pat);
		std::regex re;
		if (mode == REGEXP) {
			try { re = std::regex(pat, nocase ? std::regex::ECMAScript | std::regex::icase : std::regex::ECMAScript); }
			catch (std::exception& e) { return error(ip, std::string("couldn't compile regular expression pattern: ") + e.what()); }
		}
		auto* res = Tcl_NewListObj(0, nullptr);
		for (Tcl_Size j = std::max<Tcl_WideInt>(start, 0); j < n; ++j) {
			Tcl_Obj* item = w[k]->list[j];
			if (index >= 0) { Tcl_Size m; if (Tcl_ListObjLength(ip, item, &m)) return TCL_ERROR; item = index < m ? item->list[index] : Tcl_NewObj(); }
			std::string e = Tcl_GetString(item);
			if (nocase) e = low(e);
			bool hit;
			if (integer) { int64_t a2, b2; hit = parseInt(e, a2) && parseInt(pat, b2) && a2 == b2; }
			else if (mode == EXACT) hit = pat == e;
			else if (mode == REGEXP) hit = std::regex_search(e, re);
			else hit = globMatch(pat.c_str(), e.c_str());
			if (hit == neg) continue;
			Tcl_Obj* out = inl ? w[k]->list[j] : Tcl_NewWideIntObj(j);
			if (!all) { setResult(ip, out); return TCL_OK; }
			Tcl_ListObjAppendElement(ip, res, out);
		}
		if (all) setResult(ip, res);
		else setResult(ip, inl ? Tcl_NewObj() : Tcl_NewWideIntObj(-1));
		return TCL_OK;
	});
	def(interp, "concat", [](Tcl_Interp* ip, Words& w) {
		std::string r;
		for (size_t k = 1; k < w.size(); ++k) {
			std::string_view s = S(w[k]);
			while (!s.empty() && isspace((unsigned char)s.front())) s.remove_prefix(1);
			while (!s.empty() && isspace((unsigned char)s.back())) s.remove_suffix(1);
			if (s.empty()) continue;
			if (!r.empty()) r += ' ';
			r += s;
		}
		setResultStr(ip, r); return TCL_OK;
	});
	def(interp, "join", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2 || w.size() > 3) return wrongArgs(ip, w, "list ?joinString?");
		std::string sep = w.size() == 3 ? std::string(S(w[2])) : " ", r;
		Tcl_Size n; if (Tcl_ListObjLength(ip, w[1], &n)) return TCL_ERROR;
		for (Tcl_Size k = 0; k < n; ++k) { if (k) r += sep; r += S(w[1]->list[k]); }
		setResultStr(ip, r); return TCL_OK;
	});
	def(interp, "split", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2 || w.size() > 3) return wrongArgs(ip, w, "string ?splitChars?");
		std::string s(S(w[1])), chars = w.size() == 3 ? std::string(S(w[2])) : " \t\n\r";
		auto* l = Tcl_NewListObj(0, nullptr);
		std::string cur;
		for (char c : s) {
			if (chars.find(c) != std::string::npos) { Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(cur.data(), Tcl_Size(cur.size()))); cur.clear(); }
			else cur += c;
		}
		Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(cur.data(), Tcl_Size(cur.size())));
		setResult(ip, l); return TCL_OK;
	});
	def(interp, "expr", [](Tcl_Interp* ip, Words& w) {
		std::string e;
		for (size_t k = 1; k < w.size(); ++k) { if (k > 1) e += ' '; e += S(w[k]); }
		Tcl_Obj* r;
		if (int rc = evalExpr(ip, e, &r)) return rc;
		setResult(ip, r); return TCL_OK;
	});
	def(interp, "if", [](Tcl_Interp* ip, Words& w) {
		size_t k = 1;
		while (k < w.size()) {
			bool b;
			if (int rc = exprBool(ip, S(w[k]), b)) return rc;
			++k;
			if (k < w.size() && S(w[k]) == "then") ++k;
			if (k >= w.size()) return error(ip, "wrong # args: no script following condition");
			if (b) return evalScript(ip, S(w[k]));
			++k;
			if (k >= w.size()) { setResult(ip, Tcl_NewObj()); return TCL_OK; }
			if (S(w[k]) == "elseif") { ++k; continue; }
			if (S(w[k]) == "else") ++k;
			if (k >= w.size()) return error(ip, "wrong # args: no script following \"else\"");
			return evalScript(ip, S(w[k]));
		}
		return TCL_OK;
	});
	def(interp, "while", [](Tcl_Interp* ip, Words& w) {
		if (w.size() != 3) return wrongArgs(ip, w, "test command");
		std::string test(S(w[1])), body(S(w[2]));
		while (true) {
			bool b; if (int rc = exprBool(ip, test, b)) return rc;
			if (!b) break;
			bool stop; int rc = loopBody(ip, body, stop);
			if (stop) return rc;
		}
		setResult(ip, Tcl_NewObj()); return TCL_OK;
	});
	def(interp, "for", [](Tcl_Interp* ip, Words& w) {
		if (w.size() != 5) return wrongArgs(ip, w, "start test next command");
		std::string start(S(w[1])), test(S(w[2])), next(S(w[3])), body(S(w[4]));
		if (int rc = evalScript(ip, start)) return rc;
		while (true) {
			bool b; if (int rc = exprBool(ip, test, b)) return rc;
			if (!b) break;
			bool stop; int rc = loopBody(ip, body, stop);
			if (stop) return rc;
			if (int rc2 = evalScript(ip, next)) return rc2;
		}
		setResult(ip, Tcl_NewObj()); return TCL_OK;
	});
	def(interp, "foreach", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 4 || w.size() % 2) return wrongArgs(ip, w, "varList list ?varList list ...? command");
		std::string body(S(w.back()));
		struct L { std::vector<std::string> vars; Tcl_Obj* list; Tcl_Size n; };
		std::vector<L> ls; size_t iters = 0;
		for (size_t k = 1; k + 1 < w.size(); k += 2) {
			L l; std::string err;
			if (!splitList(S(w[k]), l.vars, &err)) return error(ip, err);
			l.list = w[k + 1];
			if (Tcl_ListObjLength(ip, l.list, &l.n)) return TCL_ERROR;
			iters = std::max(iters, (size_t(l.n) + l.vars.size() - 1) / l.vars.size());
			ls.push_back(std::move(l));
		}
		for (size_t it = 0; it < iters; ++it) {
			for (auto& l : ls) {
				for (size_t v = 0; v < l.vars.size(); ++v) {
					size_t idx = it * l.vars.size() + v;
					Tcl_Obj* val = idx < size_t(l.n) ? l.list->list[idx] : Tcl_NewObj();
					if (!setVarImpl(ip, l.vars[v], val, TCL_LEAVE_ERR_MSG)) return TCL_ERROR;
				}
			}
			bool stop; int rc = loopBody(ip, body, stop);
			if (stop) return rc;
		}
		setResult(ip, Tcl_NewObj()); return TCL_OK;
	});
	def(interp, "break", [](Tcl_Interp*, Words&) { return TCL_BREAK; });
	def(interp, "continue", [](Tcl_Interp*, Words&) { return TCL_CONTINUE; });
	def(interp, "return", [](Tcl_Interp* ip, Words& w) {
		setResult(ip, w.size() > 1 ? w.back() : Tcl_NewObj());
		return TCL_RETURN;
	});
	def(interp, "error", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2) return wrongArgs(ip, w, "message ?errorInfo? ?errorCode?");
		setResult(ip, w[1]); return TCL_ERROR;
	});
	def(interp, "catch", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2 || w.size() > 4) return wrongArgs(ip, w, "script ?resultVarName? ?optionVarName?");
		int rc = evalScript(ip, S(w[1]));
		if (w.size() >= 3) setVarImpl(ip, std::string(S(w[2])), ip->result, 0);
		if (w.size() == 4) {
			std::string o = "-code " + std::to_string(rc) + " -level 0";
			setVarImpl(ip, std::string(S(w[3])), Tcl_NewStringObj(o.data(), Tcl_Size(o.size())), 0);
		}
		setResult(ip, Tcl_NewWideIntObj(rc));
		return TCL_OK;
	});
	def(interp, "eval", [](Tcl_Interp* ip, Words& w) {
		std::string s;
		for (size_t k = 1; k < w.size(); ++k) { if (k > 1) s += ' '; s += S(w[k]); }
		return evalScript(ip, s);
	});
	def(interp, "source", [](Tcl_Interp* ip, Words& w) {
		if (w.size() != 2) return wrongArgs(ip, w, "fileName");
		return Tcl_EvalFile(ip, Tcl_GetString(w[1]));
	});
	def(interp, "global", [](Tcl_Interp* ip, Words& w) {
		if (ip->frames.size() == 1) return TCL_OK;
		for (size_t k = 1; k < w.size(); ++k) {
			std::string n = normName(S(w[k]));
			Var& v = curFrame(ip).vars[n];
			v.linkTo = n; v.linkFrame = 0;
		}
		return TCL_OK;
	});
	def(interp, "variable", [](Tcl_Interp* ip, Words& w) {
		for (size_t k = 1; k < w.size(); k += 2) {
			std::string raw(S(w[k]));
			std::string n = normName(raw);
			// variavel do namespace atual: ns::x
			std::string q = (raw.starts_with("::") || ip->curNs.empty()) ? n : ip->curNs + "::" + n;
			std::string local = n.substr(n.rfind("::") == std::string::npos ? 0 : n.rfind("::") + 2);
			if (ip->frames.size() > 1) { Var& v = curFrame(ip).vars[local]; v.linkTo = q; v.linkFrame = 0; }
			if (k + 1 < w.size()) setVarImpl(ip, "::" + q, w[k + 1], TCL_GLOBAL_ONLY);
		}
		return TCL_OK;
	});
	def(interp, "upvar", [](Tcl_Interp* ip, Words& w) {
		size_t k = 1; int target = int(ip->frames.size()) - 2;
		if (k < w.size()) {
			std::string_view lv = S(w[k]);
			if (lv.starts_with("#")) { int64_t l; if (parseInt(lv.substr(1), l)) { target = int(l); ++k; } }
			else { int64_t l; if (parseInt(lv, l) && (w.size() - k) % 2 == 1) { target = int(ip->frames.size()) - 1 - int(l); ++k; } }
		}
		if (target < 0) target = 0;
		for (; k + 1 < w.size(); k += 2) {
			Var& v = curFrame(ip).vars[normName(S(w[k + 1]))];
			v.linkTo = normName(S(w[k])); v.linkFrame = target;
		}
		return TCL_OK;
	});
	def(interp, "uplevel", [](Tcl_Interp* ip, Words& w) {
		size_t k = 1; size_t target = ip->frames.size() >= 2 ? ip->frames.size() - 2 : 0;
		if (w.size() > 2) {
			std::string_view lv = S(w[1]);
			if (lv.starts_with("#")) { int64_t l; if (parseInt(lv.substr(1), l)) { target = size_t(l); k = 2; } }
			else { int64_t l; if (parseInt(lv, l)) { target = ip->frames.size() - 1 - size_t(l); k = 2; } }
		}
		std::string s;
		for (; k < w.size(); ++k) { if (!s.empty()) s += ' '; s += S(w[k]); }
		// move temporariamente os frames acima do alvo
		std::vector<Frame> saved(std::make_move_iterator(ip->frames.begin() + target + 1),
		                         std::make_move_iterator(ip->frames.end()));
		ip->frames.resize(target + 1);
		int rc = evalScript(ip, s);
		for (auto& f : saved) ip->frames.push_back(std::move(f));
		return rc;
	});
	def(interp, "proc", [](Tcl_Interp* ip, Words& w) {
		if (w.size() != 4) return wrongArgs(ip, w, "name args body");
		auto pd = std::make_shared<ProcDef>();
		std::vector<std::string> args; std::string err;
		if (!splitList(S(w[2]), args, &err)) return error(ip, err);
		for (auto& a : args) {
			std::vector<std::string> parts; splitList(a, parts, nullptr);
			if (parts.empty()) continue;
			if (parts.size() == 1) pd->args.push_back({parts[0], std::nullopt});
			else pd->args.push_back({parts[0], parts[1]});
		}
		if (!pd->args.empty() && pd->args.back().first == "args") { pd->varargs = true; pd->args.pop_back(); }
		pd->body = S(w[3]);
		std::string_view rawName = S(w[1]);
		std::string name = normName(rawName);
		if (!ip->curNs.empty() && !rawName.starts_with("::")) name = ip->curNs + "::" + name;
		g_procs[name] = pd;
		def(ip, name.c_str(), [pd, name](Tcl_Interp* ip2, Words& cw) {
			size_t nargs = cw.size() - 1;
			size_t required = 0;
			for (auto& a : pd->args) if (!a.second) ++required;
			if (nargs < required || (!pd->varargs && nargs > pd->args.size())) {
				std::string u = name;
				for (auto& a : pd->args) u += a.second ? " ?" + a.first + "?" : " " + a.first;
				if (pd->varargs) u += " ?arg ...?";
				return error(ip2, "wrong # args: should be \"" + u + "\"");
			}
			ip2->frames.emplace_back();
			for (size_t k = 0; k < pd->args.size(); ++k) {
				Tcl_Obj* v = k < nargs ? cw[k + 1]
				           : Tcl_NewStringObj(pd->args[k].second->data(), Tcl_Size(pd->args[k].second->size()));
				setVarImpl(ip2, pd->args[k].first, v, 0);
			}
			if (pd->varargs) {
				size_t first = std::min(pd->args.size(), nargs);
				setVarImpl(ip2, "args", Tcl_NewListObj(Tcl_Size(nargs - first), cw.data() + 1 + first), 0);
			}
			// o corpo roda no namespace em que o proc foi definido
			std::string savedNs = ip2->curNs;
			auto q = name.rfind("::");
			ip2->curNs = q == std::string::npos ? "" : name.substr(0, q);
			int rc = evalScript(ip2, pd->body);
			ip2->curNs = savedNs;
			for (auto& [n, v] : ip2->frames.back().vars) if (v.value) Tcl_DecrRefCount(v.value);
			ip2->frames.pop_back();
			if (rc == TCL_RETURN) rc = TCL_OK;
			return rc;
		});
		return TCL_OK;
	});
	def(interp, "rename", [](Tcl_Interp* ip, Words& w) {
		if (w.size() != 3) return wrongArgs(ip, w, "oldName newName");
		auto it = ip->commands.find(normName(S(w[1])));
		if (it == ip->commands.end()) return error(ip, "can't rename: command doesn't exist");
		auto c = std::move(it->second);
		ip->commands.erase(it);
		std::string nn = normName(S(w[2]));
		if (!nn.empty()) { c->name = nn; ip->commands[nn] = std::move(c); }
		return TCL_OK;
	});
	def(interp, "namespace", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2) return wrongArgs(ip, w, "subcommand ?arg ...?");
		std::string_view sub = S(w[1]);
		if (sub == "eval" && w.size() >= 4) {
			std::string s;
			for (size_t k = 3; k < w.size(); ++k) { if (k > 3) s += ' '; s += S(w[k]); }
			std::string_view ns = S(w[2]);
			std::string saved = ip->curNs;
			std::string n = normName(ns);
			ip->curNs = (ns.starts_with("::") || saved.empty()) ? n : saved + "::" + n;
			int rc = evalScript(ip, s);
			ip->curNs = saved;
			return rc;
		}
		if (sub == "code" && w.size() == 3) {
			auto* l = Tcl_NewListObj(0, nullptr);
			std::string ns = "::" + ip->curNs;
			Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj("::namespace", -1));
			Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj("inscope", -1));
			Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(ns.data(), Tcl_Size(ns.size())));
			Tcl_ListObjAppendElement(ip, l, w[2]);
			setResult(ip, l); return TCL_OK;
		}
		if (sub == "inscope" && w.size() >= 4) {
			// script + args extras (como lista), avaliado no namespace
			std::string s(S(w[3]));
			for (size_t k = 4; k < w.size(); ++k) {
				auto* one = Tcl_NewListObj(1, &w[k]); Tcl_IncrRefCount(one);
				s += ' '; s += Tcl_GetString(one);
				Tcl_DecrRefCount(one);
			}
			std::string saved = ip->curNs;
			ip->curNs = normName(S(w[2]));
			int rc = evalScript(ip, s);
			ip->curNs = saved;
			return rc;
		}
		if (sub == "current") { setResultStr(ip, "::" + ip->curNs); return TCL_OK; }
		if (sub == "qualifiers" && w.size() == 3) {
			std::string n(S(w[2])); auto pos = n.rfind("::");
			setResultStr(ip, pos == std::string::npos ? "" : n.substr(0, pos)); return TCL_OK;
		}
		if (sub == "tail" && w.size() == 3) {
			std::string n(S(w[2])); auto pos = n.rfind("::");
			setResultStr(ip, pos == std::string::npos ? n : n.substr(pos + 2)); return TCL_OK;
		}
		if (sub == "export") {
			for (size_t k = 2; k < w.size(); ++k) {
				std::string pat(S(w[k]));
				if (pat == "-clear") { g_exports[ip->curNs].clear(); continue; }
				g_exports[ip->curNs].push_back(pat);
			}
			return TCL_OK;
		}
		if (sub == "import") {
			for (size_t k = 2; k < w.size(); ++k) {
				std::string spec(S(w[k]));
				if (spec == "-force") continue;
				spec = normName(spec);
				auto pos = spec.rfind("::");
				if (pos == std::string::npos) continue;
				std::string ns = spec.substr(0, pos), pat = spec.substr(pos + 2);
				// relativo ao namespace atual?
				if (!ip->curNs.empty() && !std::string_view(S(w[k])).starts_with("::") &&
				    !g_exports.count(ns) && g_exports.count(ip->curNs + "::" + ns)) ns = ip->curNs + "::" + ns;
				auto& ex = g_exports[ns];
				std::vector<std::string> names;
				for (auto& [n, c] : ip->commands) {
					if (n.size() <= ns.size() + 2 || n.compare(0, ns.size() + 2, ns + "::") != 0) continue;
					std::string tail = n.substr(ns.size() + 2);
					if (tail.find("::") != std::string::npos || !globMatch(pat.c_str(), tail.c_str())) continue;
					bool exported = false;
					for (auto& e : ex) if (globMatch(e.c_str(), tail.c_str())) exported = true;
					if (exported) names.push_back(tail);
				}
				for (auto& tail : names) {
					std::string target = ns + "::" + tail;
					std::string alias = ip->curNs.empty() ? tail : ip->curNs + "::" + tail;
					if (alias == target) continue;
					def(ip, alias.c_str(), [target](Tcl_Interp* ip2, Words& cw) {
						std::vector<Tcl_Obj*> v(cw.begin(), cw.end());
						Tcl_Obj* t = Tcl_NewStringObj(target.data(), Tcl_Size(target.size()));
						Tcl_IncrRefCount(t);
						v[0] = t;
						int r = invoke(ip2, v);
						Tcl_DecrRefCount(t);
						return r;
					});
				}
			}
			return TCL_OK;
		}
		if (sub == "children") {
			std::string base = w.size() >= 3 ? normName(S(w[2])) : ip->curNs;
			std::set<std::string> kids;
			for (auto& [n, c] : ip->commands) {
				std::string pre = base.empty() ? "" : base + "::";
				if (n.compare(0, pre.size(), pre) != 0) continue;
				auto rest = n.substr(pre.size());
				auto q = rest.find("::");
				if (q != std::string::npos) kids.insert("::" + pre + rest.substr(0, q));
			}
			auto* l = Tcl_NewListObj(0, nullptr);
			for (auto& k2 : kids) Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(k2.data(), Tcl_Size(k2.size())));
			setResult(ip, l); return TCL_OK;
		}
		if (sub == "exists" && w.size() == 3) {
			std::string ns = normName(S(w[2])) + "::";
			bool found = false;
			for (auto& [n, c] : ip->commands) if (n.compare(0, ns.size(), ns) == 0) { found = true; break; }
			setResult(ip, Tcl_NewBooleanObj(found)); return TCL_OK;
		}
		if (sub == "which" && w.size() >= 3) {
			std::string n(S(w[w.size() - 1]));
			Command* c = findCmd(ip, n);
			std::string r;
			if (c) for (auto& [k2, v] : ip->commands) if (v.get() == c) { r = "::" + k2; break; }
			setResultStr(ip, r); return TCL_OK;
		}
		return TCL_OK; // ensemble, delete, code...: no-op
	});
	def(interp, "info", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2) return wrongArgs(ip, w, "subcommand ?arg ...?");
		std::string_view sub = S(w[1]);
		if (sub == "exists" && w.size() == 3) {
			auto [f, n] = resolveVar(ip, std::string(S(w[2])), 0);
			auto it = f->vars.find(n);
			setResult(ip, Tcl_NewBooleanObj(it != f->vars.end() && it->second.value));
			return TCL_OK;
		}
		if (sub == "commands") {
			std::string pat = w.size() == 3 ? normName(S(w[2])) : "*";
			auto* l = Tcl_NewListObj(0, nullptr);
			for (auto& [n, c] : ip->commands) {
				if (globMatch(pat.c_str(), n.c_str()))
					Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(n.data(), Tcl_Size(n.size())));
			}
			setResult(ip, l); return TCL_OK;
		}
		if (sub == "level") { setResult(ip, Tcl_NewWideIntObj(Tcl_WideInt(ip->frames.size() - 1))); return TCL_OK; }
		if (sub == "procs") {
			std::string pat = w.size() == 3 ? normName(S(w[2])) : "*";
			auto* l = Tcl_NewListObj(0, nullptr);
			for (auto& [n, pd] : g_procs)
				if (ip->commands.count(n) && globMatch(pat.c_str(), n.c_str()))
					Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(n.data(), Tcl_Size(n.size())));
			setResult(ip, l); return TCL_OK;
		}
		if ((sub == "args" || sub == "body") && w.size() == 3) {
			auto it = g_procs.find(normName(S(w[2])));
			if (it == g_procs.end()) return error(ip, "\"" + std::string(S(w[2])) + "\" isn't a procedure");
			if (sub == "body") { setResultStr(ip, it->second->body); return TCL_OK; }
			auto* l = Tcl_NewListObj(0, nullptr);
			for (auto& a : it->second->args) Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(a.first.data(), Tcl_Size(a.first.size())));
			if (it->second->varargs) Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj("args", 4));
			setResult(ip, l); return TCL_OK;
		}
		if (sub == "vars" || sub == "globals" || sub == "locals") {
			std::string pat = w.size() == 3 ? std::string(S(w[2])) : "*";
			Frame& f = sub == "globals" ? ip->frames.front() : ip->frames.back();
			std::set<std::string> names;
			for (auto& [n, v] : f.vars) {
				std::string base = n.substr(0, n.find('('));
				if (globMatch(pat.c_str(), base.c_str())) names.insert(base);
			}
			auto* l = Tcl_NewListObj(0, nullptr);
			for (auto& n : names) Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(n.data(), Tcl_Size(n.size())));
			setResult(ip, l); return TCL_OK;
		}
		if (sub == "complete") { setResult(ip, Tcl_NewBooleanObj(true)); return TCL_OK; }
		if (sub == "tclversion" || sub == "patchlevel") { setResultStr(ip, "8.6"); return TCL_OK; }
		return error(ip, "info: unsupported subcommand \"" + std::string(sub) + "\"");
	});
	def(interp, "string", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 3) return wrongArgs(ip, w, "subcommand ?arg ...?");
		std::string_view sub = S(w[1]);
		std::string a(S(w[2]));
		if (sub == "length") { setResult(ip, Tcl_NewWideIntObj(Tcl_WideInt(a.size()))); return TCL_OK; }
		if (sub == "tolower") { for (auto& c : a) c = char(tolower((unsigned char)c)); setResultStr(ip, a); return TCL_OK; }
		if (sub == "toupper") { for (auto& c : a) c = char(toupper((unsigned char)c)); setResultStr(ip, a); return TCL_OK; }
		if (sub == "trim" || sub == "trimleft" || sub == "trimright") {
			std::string chars = w.size() > 3 ? std::string(S(w[3])) : " \t\n\r";
			size_t b = 0, e = a.size();
			if (sub != "trimright") while (b < e && chars.find(a[b]) != std::string::npos) ++b;
			if (sub != "trimleft") while (e > b && chars.find(a[e - 1]) != std::string::npos) --e;
			setResultStr(ip, a.substr(b, e - b)); return TCL_OK;
		}
		if ((sub == "equal" || sub == "compare") && w.size() >= 4) {
			std::string x(S(w[w.size() - 2])), y(S(w.back()));
			bool nocase = false;
			for (size_t k = 2; k + 2 < w.size(); ++k) if (S(w[k]) == "-nocase") nocase = true;
			if (nocase) { for (auto& c : x) c = char(tolower((unsigned char)c)); for (auto& c : y) c = char(tolower((unsigned char)c)); }
			int c = x.compare(y);
			setResult(ip, Tcl_NewWideIntObj(sub == "equal" ? (c == 0) : (c < 0 ? -1 : c > 0)));
			return TCL_OK;
		}
		if (sub == "match" && w.size() >= 4) {
			setResult(ip, Tcl_NewBooleanObj(globMatch(Tcl_GetString(w[w.size() - 2]), Tcl_GetString(w.back()))));
			return TCL_OK;
		}
		if (sub == "first" && w.size() >= 4) {
			auto pos = std::string(S(w[3])).find(a);
			setResult(ip, Tcl_NewWideIntObj(pos == std::string::npos ? -1 : Tcl_WideInt(pos))); return TCL_OK;
		}
		if (sub == "last" && w.size() >= 4) {
			auto pos = std::string(S(w[3])).rfind(a);
			setResult(ip, Tcl_NewWideIntObj(pos == std::string::npos ? -1 : Tcl_WideInt(pos))); return TCL_OK;
		}
		if ((sub == "index" && w.size() == 4) || (sub == "range" && w.size() == 5)) {
			auto idx = [&](std::string_view s, Tcl_WideInt& out) {
				if (s.starts_with("end")) { out = Tcl_WideInt(a.size()) - 1; int64_t off = 0; if (s.size() > 3) parseInt(s.substr(3), off); out += off; return true; }
				int64_t v; if (!parseInt(s, v)) return false; out = v; return true;
			};
			Tcl_WideInt f, l;
			if (!idx(S(w[3]), f)) return error(ip, "bad index");
			if (sub == "index") l = f; else if (!idx(S(w[4]), l)) return error(ip, "bad index");
			f = std::max<Tcl_WideInt>(f, 0); l = std::min<Tcl_WideInt>(l, Tcl_WideInt(a.size()) - 1);
			setResultStr(ip, f <= l ? a.substr(size_t(f), size_t(l - f + 1)) : ""); return TCL_OK;
		}
		if (sub == "repeat" && w.size() == 4) {
			Tcl_WideInt n; if (Tcl_GetWideIntFromObj(ip, w[3], &n)) return TCL_ERROR;
			std::string r; for (Tcl_WideInt k = 0; k < n; ++k) r += a;
			setResultStr(ip, r); return TCL_OK;
		}
		if (sub == "is" && w.size() >= 4) {
			std::string cls(a), v(S(w.back())); int64_t i; double d; bool b;
			bool r = cls == "integer" ? parseInt(v, i) : cls == "double" ? (parseInt(v, i) || parseDouble(v, d))
			       : cls == "boolean" ? parseBool(v, b) : false;
			setResult(ip, Tcl_NewBooleanObj(r)); return TCL_OK;
		}
		if (sub == "map" && w.size() >= 4) {
			bool nocase = false; size_t k = 2;
			if (S(w[k]) == "-nocase") { nocase = true; ++k; }
			if (w.size() != k + 2) return wrongArgs(ip, w, "map ?-nocase? charMap string");
			std::vector<std::string> m; std::string err;
			if (!splitList(S(w[k]), m, &err)) return error(ip, err);
			if (m.size() % 2) return error(ip, "char map list unbalanced");
			std::string src(S(w[k + 1])), out;
			auto low = [](std::string x) { for (auto& c : x) c = char(tolower((unsigned char)c)); return x; };
			std::string srcCmp = nocase ? low(src) : src;
			for (size_t i = 0; i < src.size();) {
				bool hit = false;
				for (size_t j = 0; j + 1 < m.size(); j += 2) {
					const std::string key = nocase ? low(m[j]) : m[j];
					if (!key.empty() && srcCmp.compare(i, key.size(), key) == 0) {
						out += m[j + 1]; i += key.size(); hit = true; break;
					}
				}
				if (!hit) out += src[i++];
			}
			setResultStr(ip, out); return TCL_OK;
		}
		if (sub == "reverse") { std::reverse(a.begin(), a.end()); setResultStr(ip, a); return TCL_OK; }
		if (sub == "cat") { std::string r; for (size_t k = 2; k < w.size(); ++k) r += S(w[k]); setResultStr(ip, r); return TCL_OK; }
		return error(ip, "string: unsupported subcommand \"" + std::string(sub) + "\"");
	});
	def(interp, "dict", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2) return wrongArgs(ip, w, "subcommand ?arg ...?");
		std::string_view sub = S(w[1]);
		if (sub == "create") {
			auto* d = Tcl_NewDictObj();
			for (size_t k = 2; k + 1 < w.size(); k += 2) Tcl_DictObjPut(ip, d, w[k], w[k + 1]);
			setResult(ip, d); return TCL_OK;
		}
		if ((sub == "get" || sub == "exists") && w.size() >= 3) {
			Tcl_Obj* cur = w[2];
			for (size_t k = 3; k < w.size(); ++k) {
				Tcl_Obj* v;
				if (Tcl_DictObjGet(ip, cur, w[k], &v)) return TCL_ERROR;
				if (!v) {
					if (sub == "exists") { setResult(ip, Tcl_NewBooleanObj(0)); return TCL_OK; }
					return error(ip, std::string("key \"") + Tcl_GetString(w[k]) + "\" not known in dictionary");
				}
				cur = v;
			}
			setResult(ip, sub == "exists" ? Tcl_NewBooleanObj(1) : cur); return TCL_OK;
		}
		if (sub == "set" && w.size() == 5) {
			std::string name(S(w[2]));
			Tcl_Obj* v = getVarImpl(ip, name, 0);
			Tcl_Obj* d = v ? Tcl_DuplicateObj(v) : Tcl_NewDictObj();
			Tcl_IncrRefCount(d);
			int rc = Tcl_DictObjPut(ip, d, w[3], w[4]);
			if (rc == TCL_OK) { Tcl_Obj* r = setVarImpl(ip, name, d, TCL_LEAVE_ERR_MSG); if (r) setResult(ip, r); else rc = TCL_ERROR; }
			Tcl_DecrRefCount(d);
			return rc;
		}
		if ((sub == "keys" || sub == "values") && w.size() == 3) {
			if (setDictFromAny(ip, w[2])) return TCL_ERROR;
			auto* l = Tcl_NewListObj(0, nullptr);
			for (size_t k = (sub == "keys" ? 0 : 1); k < w[2]->list.size(); k += 2) Tcl_ListObjAppendElement(ip, l, w[2]->list[k]);
			setResult(ip, l); return TCL_OK;
		}
		return error(ip, "dict: unsupported subcommand \"" + std::string(sub) + "\"");
	});
	def(interp, "switch", [](Tcl_Interp* ip, Words& w) {
		size_t k = 1; bool glob = false;
		while (k < w.size() && S(w[k]).starts_with("-")) {
			if (S(w[k]) == "-glob") glob = true;
			if (S(w[k]) == "--") { ++k; break; }
			++k;
		}
		if (k >= w.size()) return wrongArgs(ip, w, "?options? string pattern body ?pattern body ...?");
		std::string val(S(w[k++]));
		std::vector<std::string> pairs;
		if (w.size() - k == 1) { std::string err; if (!splitList(S(w[k]), pairs, &err)) return error(ip, err); }
		else for (; k < w.size(); ++k) pairs.emplace_back(S(w[k]));
		for (size_t j = 0; j + 1 < pairs.size(); j += 2) {
			bool m = pairs[j] == "default" || (glob ? globMatch(pairs[j].c_str(), val.c_str()) : pairs[j] == val);
			if (!m) continue;
			while (pairs[j + 1] == "-" && j + 3 < pairs.size()) j += 2;
			return evalScript(ip, pairs[j + 1]);
		}
		return TCL_OK;
	});
	def(interp, "format", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2) return wrongArgs(ip, w, "formatString ?arg ...?");
		std::string f(S(w[1])), out; size_t a = 2;
		for (size_t k = 0; k < f.size(); ++k) {
			if (f[k] != '%') { out += f[k]; continue; }
			size_t st = k++;
			if (k < f.size() && f[k] == '%') { out += '%'; continue; }
			while (k < f.size() && strchr("-+ #0123456789.l", f[k])) ++k;
			if (k >= f.size()) break;
			std::string spec = f.substr(st, k - st);
			spec.erase(std::remove(spec.begin(), spec.end(), 'l'), spec.end());
			char conv = f[k]; char buf[512];
			if (a >= w.size()) return error(ip, "not enough arguments for all format specifiers");
			Tcl_Obj* arg = w[a++];
			if (strchr("dixXuoc", conv)) {
				Tcl_WideInt v; if (Tcl_GetWideIntFromObj(ip, arg, &v)) return TCL_ERROR;
				snprintf(buf, sizeof(buf), (spec + "ll" + conv).c_str(), (long long)v);
			} else if (strchr("feEgG", conv)) {
				double v; if (Tcl_GetDoubleFromObj(ip, arg, &v)) return TCL_ERROR;
				snprintf(buf, sizeof(buf), (spec + conv).c_str(), v);
			} else {
				snprintf(buf, sizeof(buf), (spec + 's').c_str(), Tcl_GetString(arg));
			}
			out += buf;
		}
		setResultStr(ip, out); return TCL_OK;
	});
	def(interp, "after", [](Tcl_Interp*, Words&) { return TCL_OK; });
	def(interp, "package", [](Tcl_Interp*, Words&) { return TCL_OK; });
	registerExtra(interp);
}

#include "minitcl_extra.inc"
