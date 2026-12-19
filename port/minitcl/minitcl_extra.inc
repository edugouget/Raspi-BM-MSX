// MSXPi mini-Tcl: comandos extras para o console (lsort, regexp, regsub, clock,
// file, glob, array, scan). Incluido no fim de minitcl.cpp (usa seus auxiliares).

#include <ctime>
#include <dirent.h>
#include <regex>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

static Tcl_Obj* listOf(Tcl_Interp* ip, const std::vector<std::string>& v)
{
	auto* l = Tcl_NewListObj(0, nullptr);
	for (auto& s : v) Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(s.data(), Tcl_Size(s.size())));
	return l;
}

static int dictCompare(const std::string& a, const std::string& b)
{
	// ordem "dictionary": ignora caixa e compara numeros pelo valor
	size_t i = 0, j = 0;
	while (i < a.size() && j < b.size()) {
		if (isdigit((unsigned char)a[i]) && isdigit((unsigned char)b[j])) {
			size_t i2 = i, j2 = j;
			while (i2 < a.size() && isdigit((unsigned char)a[i2])) ++i2;
			while (j2 < b.size() && isdigit((unsigned char)b[j2])) ++j2;
			long long x = std::stoll(a.substr(i, std::min<size_t>(i2 - i, 18)));
			long long y = std::stoll(b.substr(j, std::min<size_t>(j2 - j, 18)));
			if (x != y) return x < y ? -1 : 1;
			i = i2; j = j2; continue;
		}
		int ca = tolower((unsigned char)a[i]), cb = tolower((unsigned char)b[j]);
		if (ca != cb) return ca < cb ? -1 : 1;
		++i; ++j;
	}
	if (a.size() - i != b.size() - j) return (a.size() - i) < (b.size() - j) ? -1 : 1;
	return a.compare(b) < 0 ? -1 : a.compare(b) > 0 ? 1 : 0;
}

// Tcl (ARE) -> std::regex ECMAScript: as diferencas comuns sao poucas
static bool makeRegex(Tcl_Interp* ip, const std::string& pat, bool nocase, std::regex& re)
{
	try {
		auto flags = std::regex::ECMAScript;
		if (nocase) flags |= std::regex::icase;
		re = std::regex(pat, flags);
		return true;
	} catch (std::regex_error& e) {
		error(ip, "couldn't compile regular expression pattern: " + std::string(e.what()));
		return false;
	}
}

// trace add variable: chama o script com (nome1 nome2 operacao)
struct ScriptTrace { std::string var, cmd; int ops; };
static std::vector<std::unique_ptr<ScriptTrace>> g_scriptTraces;

static char* scriptTraceProc(ClientData cd, Tcl_Interp* ip, const char* n1, const char* n2, int flags)
{
	auto* t = static_cast<ScriptTrace*>(cd);
	const char* op = (flags & TCL_TRACE_WRITES) ? "write" : (flags & TCL_TRACE_READS) ? "read" : "unset";
	std::string name = n1 ? n1 : "", idx = n2 ? n2 : "";
	auto par = name.find('(');
	if (idx.empty() && par != std::string::npos && name.back() == ')') { idx = name.substr(par + 1, name.size() - par - 2); name.resize(par); }
	auto* l = Tcl_NewListObj(0, nullptr);
	Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(name.data(), Tcl_Size(name.size())));
	Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(idx.data(), Tcl_Size(idx.size())));
	Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(op, -1));
	std::string script = t->cmd + " " + Tcl_GetString(l);
	Tcl_DecrRefCount(l);
	Tcl_Obj* saved = ip->result; if (saved) Tcl_IncrRefCount(saved);
	int rc = evalScript(ip, script);
	static std::string errMsg;
	char* ret = nullptr;
	if (rc == TCL_ERROR) { errMsg = Tcl_GetString(ip->result); ret = errMsg.data(); }
	if (saved) { setResult(ip, saved); Tcl_DecrRefCount(saved); }
	return ret;
}

static int traceOps(Tcl_Interp* ip, std::string_view spec, int& ops)
{
	ops = 0;
	std::vector<std::string> v; splitList(spec, v, nullptr);
	if (v.size() == 1 && v[0].find_first_not_of("rwu") == std::string::npos && v[0].size() <= 3) {
		for (char c : v[0]) ops |= c == 'r' ? TCL_TRACE_READS : c == 'w' ? TCL_TRACE_WRITES : TCL_TRACE_UNSETS;
		return TCL_OK;
	}
	for (auto& o : v) {
		if (o == "read") ops |= TCL_TRACE_READS;
		else if (o == "write") ops |= TCL_TRACE_WRITES;
		else if (o == "unset") ops |= TCL_TRACE_UNSETS;
		else if (o == "array") {}
		else return error(ip, "bad operation \"" + o + "\"");
	}
	return TCL_OK;
}

// indice de lista: inteiro, end, end-N, end+N, N+M
static int listIdx(Tcl_Interp* ip, Tcl_Obj* o, Tcl_Size n, Tcl_WideInt& out)
{
	std::string s(S(o));
	if (s.starts_with("end")) { out = n - 1; int64_t off = 0; if (s.size() > 3) parseInt(s.substr(3), off); out += off; return TCL_OK; }
	auto pm = s.find_first_of("+-", 1);
	if (pm != std::string::npos) {
		int64_t a = 0, b = 0;
		if (parseInt(s.substr(0, pm), a) && parseInt(s.substr(pm + 1), b)) { out = s[pm] == '+' ? a + b : a - b; return TCL_OK; }
	}
	return Tcl_GetWideIntFromObj(ip, o, &out);
}

static Tcl_Obj* listFrom(Tcl_Interp* ip, const std::vector<Tcl_Obj*>& v)
{
	return Tcl_NewListObj(Tcl_Size(v.size()), const_cast<Tcl_Obj**>(v.data()));
	(void)ip;
}

// --- dict: subcomandos extras (o builtin trata create/get/exists/set/keys/values)
using DictPairs = std::vector<std::pair<std::string, Tcl_Obj*>>;
static int dictPairs(Tcl_Interp* ip, Tcl_Obj* d, DictPairs& out)
{
	out.clear();
	if (!d) return TCL_OK;
	if (setDictFromAny(ip, d)) return TCL_ERROR;
	for (size_t k = 0; k + 1 < d->list.size(); k += 2) out.emplace_back(Tcl_GetString(d->list[k]), d->list[k + 1]);
	return TCL_OK;
}
static Tcl_Obj* dictFrom(Tcl_Interp* ip, const DictPairs& p)
{
	auto* d = Tcl_NewDictObj();
	for (auto& [k, v] : p) {
		Tcl_Obj* ko = Tcl_NewStringObj(k.data(), Tcl_Size(k.size()));
		Tcl_IncrRefCount(ko);
		Tcl_DictObjPut(ip, d, ko, v);
		Tcl_DecrRefCount(ko);
	}
	return d;
}
// devolve novo dict com d[keys...] = value (cria niveis que faltam)
static int dictSetNested(Tcl_Interp* ip, Tcl_Obj* d, Tcl_Obj* const* keys, size_t nk, Tcl_Obj* value, Tcl_Obj*& out)
{
	DictPairs p; if (dictPairs(ip, d, p)) return TCL_ERROR;
	std::string key(S(keys[0]));
	auto it = std::find_if(p.begin(), p.end(), [&](auto& e) { return e.first == key; });
	Tcl_Obj* nv = value;
	if (nk > 1) {
		if (dictSetNested(ip, it == p.end() ? nullptr : it->second, keys + 1, nk - 1, value, nv)) return TCL_ERROR;
	}
	if (it == p.end()) p.emplace_back(key, nv); else it->second = nv;
	out = dictFrom(ip, p);
	return TCL_OK;
}
static int dictUnsetNested(Tcl_Interp* ip, Tcl_Obj* d, Tcl_Obj* const* keys, size_t nk, Tcl_Obj*& out)
{
	DictPairs p; if (dictPairs(ip, d, p)) return TCL_ERROR;
	std::string key(S(keys[0]));
	auto it = std::find_if(p.begin(), p.end(), [&](auto& e) { return e.first == key; });
	if (it != p.end()) {
		if (nk == 1) p.erase(it);
		else { Tcl_Obj* nv; if (dictUnsetNested(ip, it->second, keys + 1, nk - 1, nv)) return TCL_ERROR; it->second = nv; }
	} else if (nk > 1) {
		return error(ip, "key \"" + key + "\" not known in dictionary");
	}
	out = dictFrom(ip, p);
	return TCL_OK;
}
static int dictStore(Tcl_Interp* ip, const std::string& var, Tcl_Obj* d)
{
	Tcl_IncrRefCount(d);
	Tcl_Obj* r = setVarImpl(ip, var, d, TCL_LEAVE_ERR_MSG);
	Tcl_DecrRefCount(d);
	if (!r) return TCL_ERROR;
	setResult(ip, r);
	return TCL_OK;
}

static void registerExtra(Tcl_Interp* interp)
{
	{
		auto oldDict = interp->commands["dict"]->builtin;
		def(interp, "dict", [oldDict](Tcl_Interp* ip, Words& w) -> int {
			if (w.size() < 2) return oldDict(ip, w);
			std::string_view sub = S(w[1]);
			if (sub == "size" && w.size() == 3) {
				DictPairs p; if (dictPairs(ip, w[2], p)) return TCL_ERROR;
				setResult(ip, Tcl_NewWideIntObj(Tcl_WideInt(p.size()))); return TCL_OK;
			}
			if (sub == "set" && w.size() > 5) {
				std::string var(S(w[2]));
				Tcl_Obj* cur = getVarImpl(ip, var, 0);
				Tcl_Obj* nd;
				if (dictSetNested(ip, cur, w.data() + 3, w.size() - 4, w.back(), nd)) return TCL_ERROR;
				return dictStore(ip, var, nd);
			}
			if (sub == "unset" && w.size() >= 4) {
				std::string var(S(w[2]));
				Tcl_Obj* cur = getVarImpl(ip, var, 0);
				Tcl_Obj* nd;
				if (dictUnsetNested(ip, cur, w.data() + 3, w.size() - 3, nd)) return TCL_ERROR;
				return dictStore(ip, var, nd);
			}
			if ((sub == "append" || sub == "lappend" || sub == "incr") && w.size() >= 4) {
				std::string var(S(w[2]));
				Tcl_Obj* cur = getVarImpl(ip, var, 0);
				Tcl_Obj* old = nullptr;
				if (cur && Tcl_DictObjGet(ip, cur, w[3], &old)) return TCL_ERROR;
				Tcl_Obj* nv;
				if (sub == "incr") {
					Tcl_WideInt a = 0, b = 1;
					if (old && Tcl_GetWideIntFromObj(ip, old, &a)) return TCL_ERROR;
					if (w.size() > 4 && Tcl_GetWideIntFromObj(ip, w[4], &b)) return TCL_ERROR;
					nv = Tcl_NewWideIntObj(a + b);
				} else if (sub == "append") {
					std::string s = old ? std::string(S(old)) : "";
					for (size_t k = 4; k < w.size(); ++k) s += S(w[k]);
					nv = Tcl_NewStringObj(s.data(), Tcl_Size(s.size()));
				} else {
					nv = old ? Tcl_DuplicateObj(old) : Tcl_NewListObj(0, nullptr);
					for (size_t k = 4; k < w.size(); ++k) Tcl_ListObjAppendElement(ip, nv, w[k]);
				}
				Tcl_Obj* nd;
				if (dictSetNested(ip, cur, w.data() + 3, 1, nv, nd)) return TCL_ERROR;
				return dictStore(ip, var, nd);
			}
			if (sub == "for" && w.size() == 5) {
				std::vector<std::string> kv; std::string err;
				if (!splitList(S(w[2]), kv, &err)) return error(ip, err);
				if (kv.size() != 2) return error(ip, "must have exactly two variable names");
				DictPairs p; if (dictPairs(ip, w[3], p)) return TCL_ERROR;
				for (auto& e : p) Tcl_IncrRefCount(e.second);
				std::string body(S(w[4]));
				int rc = TCL_OK;
				for (auto& [k, v] : p) {
					if (!setVarImpl(ip, kv[0], Tcl_NewStringObj(k.data(), Tcl_Size(k.size())), TCL_LEAVE_ERR_MSG) ||
					    !setVarImpl(ip, kv[1], v, TCL_LEAVE_ERR_MSG)) { rc = TCL_ERROR; break; }
					rc = evalScript(ip, body);
					if (rc == TCL_CONTINUE) { rc = TCL_OK; continue; }
					if (rc == TCL_BREAK) { rc = TCL_OK; break; }
					if (rc != TCL_OK) break;
				}
				for (auto& e : p) Tcl_DecrRefCount(e.second);
				if (rc == TCL_OK) setResult(ip, Tcl_NewObj());
				return rc;
			}
			if (sub == "merge") {
				DictPairs all;
				for (size_t k = 2; k < w.size(); ++k) {
					DictPairs p; if (dictPairs(ip, w[k], p)) return TCL_ERROR;
					for (auto& e : p) {
						auto it = std::find_if(all.begin(), all.end(), [&](auto& x) { return x.first == e.first; });
						if (it == all.end()) all.push_back(e); else it->second = e.second;
					}
				}
				setResult(ip, dictFrom(ip, all)); return TCL_OK;
			}
			if ((sub == "remove" || sub == "replace") && w.size() >= 3) {
				DictPairs p; if (dictPairs(ip, w[2], p)) return TCL_ERROR;
				if (sub == "remove") {
					for (size_t k = 3; k < w.size(); ++k) {
						std::string key(S(w[k]));
						p.erase(std::remove_if(p.begin(), p.end(), [&](auto& e) { return e.first == key; }), p.end());
					}
				} else {
					if ((w.size() - 3) % 2) return wrongArgs(ip, w, "replace dictionary ?key value ...?");
					for (size_t k = 3; k + 1 < w.size(); k += 2) {
						std::string key(S(w[k]));
						auto it = std::find_if(p.begin(), p.end(), [&](auto& e) { return e.first == key; });
						if (it == p.end()) p.emplace_back(key, w[k + 1]); else it->second = w[k + 1];
					}
				}
				setResult(ip, dictFrom(ip, p)); return TCL_OK;
			}
			if ((sub == "keys" || sub == "values") && w.size() == 4) {
				DictPairs p; if (dictPairs(ip, w[2], p)) return TCL_ERROR;
				std::string pat(S(w[3]));
				auto* l = Tcl_NewListObj(0, nullptr);
				for (auto& [k, v] : p) {
					const char* subj = sub == "keys" ? k.c_str() : Tcl_GetString(v);
					if (!globMatch(pat.c_str(), subj)) continue;
					if (sub == "keys") Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(k.data(), Tcl_Size(k.size())));
					else Tcl_ListObjAppendElement(ip, l, v);
				}
				setResult(ip, l); return TCL_OK;
			}
			if (sub == "filter" && w.size() >= 5) {
				DictPairs p; if (dictPairs(ip, w[2], p)) return TCL_ERROR;
				std::string_view how = S(w[3]);
				if (how != "key" && how != "value") return error(ip, "dict filter: only key/value filters are supported");
				DictPairs r;
				for (auto& e : p) {
					const char* subj = how == "key" ? e.first.c_str() : Tcl_GetString(e.second);
					for (size_t k = 4; k < w.size(); ++k) if (globMatch(Tcl_GetString(w[k]), subj)) { r.push_back(e); break; }
				}
				setResult(ip, dictFrom(ip, r)); return TCL_OK;
			}
			if ((sub == "getdef" || sub == "getwithdefault") && w.size() >= 5) {
				Tcl_Obj* cur = w[2];
				for (size_t k = 3; k + 1 < w.size(); ++k) {
					Tcl_Obj* v = nullptr;
					if (Tcl_DictObjGet(ip, cur, w[k], &v)) return TCL_ERROR;
					if (!v) { setResult(ip, w.back()); return TCL_OK; }
					cur = v;
				}
				setResult(ip, cur); return TCL_OK;
			}
			if (sub == "info") { setResultStr(ip, ""); return TCL_OK; }
			return oldDict(ip, w);
		});
	}

	def(interp, "lreverse", [](Tcl_Interp* ip, Words& w) {
		if (w.size() != 2) return wrongArgs(ip, w, "list");
		Tcl_Size n; if (Tcl_ListObjLength(ip, w[1], &n)) return TCL_ERROR;
		std::vector<Tcl_Obj*> v(w[1]->list.rbegin(), w[1]->list.rend());
		setResult(ip, listFrom(ip, v)); return TCL_OK;
	});
	def(interp, "lrepeat", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2) return wrongArgs(ip, w, "count ?value ...?");
		Tcl_WideInt c; if (Tcl_GetWideIntFromObj(ip, w[1], &c)) return TCL_ERROR;
		if (c < 0) return error(ip, "bad count \"" + std::string(S(w[1])) + "\": must be integer >= 0");
		std::vector<Tcl_Obj*> v;
		for (Tcl_WideInt i = 0; i < c; ++i) for (size_t k = 2; k < w.size(); ++k) v.push_back(w[k]);
		setResult(ip, listFrom(ip, v)); return TCL_OK;
	});
	def(interp, "linsert", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 3) return wrongArgs(ip, w, "list index ?element ...?");
		Tcl_Size n; if (Tcl_ListObjLength(ip, w[1], &n)) return TCL_ERROR;
		Tcl_WideInt i;
		if (S(w[2]) == "end") i = n; else if (listIdx(ip, w[2], n, i)) return TCL_ERROR;
		if (S(w[2]).starts_with("end") && S(w[2]) != "end") ++i; // end-1 insere antes do ultimo+1
		i = std::clamp<Tcl_WideInt>(i, 0, n);
		std::vector<Tcl_Obj*> v(w[1]->list.begin(), w[1]->list.end());
		v.insert(v.begin() + i, w.begin() + 3, w.end());
		setResult(ip, listFrom(ip, v)); return TCL_OK;
	});
	def(interp, "lreplace", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 4) return wrongArgs(ip, w, "list first last ?element ...?");
		Tcl_Size n; if (Tcl_ListObjLength(ip, w[1], &n)) return TCL_ERROR;
		Tcl_WideInt a, b;
		if (listIdx(ip, w[2], n, a) || listIdx(ip, w[3], n, b)) return TCL_ERROR;
		a = std::clamp<Tcl_WideInt>(a, 0, n);
		b = std::min<Tcl_WideInt>(b, n - 1);
		std::vector<Tcl_Obj*> v(w[1]->list.begin(), w[1]->list.end());
		if (b >= a) v.erase(v.begin() + a, v.begin() + b + 1);
		v.insert(v.begin() + a, w.begin() + 4, w.end());
		setResult(ip, listFrom(ip, v)); return TCL_OK;
	});
	def(interp, "lassign", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2) return wrongArgs(ip, w, "list ?varName ...?");
		Tcl_Size n; if (Tcl_ListObjLength(ip, w[1], &n)) return TCL_ERROR;
		std::vector<Tcl_Obj*> items(w[1]->list.begin(), w[1]->list.end());
		for (auto* o : items) Tcl_IncrRefCount(o);
		size_t k = 2;
		for (; k < w.size(); ++k) {
			Tcl_Obj* val = k - 2 < items.size() ? items[k - 2] : Tcl_NewObj();
			if (!setVarImpl(ip, std::string(S(w[k])), val, TCL_LEAVE_ERR_MSG)) { for (auto* o : items) Tcl_DecrRefCount(o); return TCL_ERROR; }
		}
		std::vector<Tcl_Obj*> rest;
		for (size_t i = w.size() - 2; i < items.size(); ++i) rest.push_back(items[i]);
		setResult(ip, listFrom(ip, rest));
		for (auto* o : items) Tcl_DecrRefCount(o);
		return TCL_OK;
	});
	def(interp, "lmap", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 4 || w.size() % 2) return wrongArgs(ip, w, "varList list ?varList list ...? command");
		std::string body(S(w.back()));
		struct L { std::vector<std::string> vars; std::vector<Tcl_Obj*> items; };
		std::vector<L> ls; size_t iters = 0;
		for (size_t k = 1; k + 1 < w.size(); k += 2) {
			L l; std::string err;
			if (!splitList(S(w[k]), l.vars, &err)) return error(ip, err);
			if (l.vars.empty()) return error(ip, "foreach varlist is empty");
			Tcl_Size n; if (Tcl_ListObjLength(ip, w[k + 1], &n)) return TCL_ERROR;
			l.items.assign(w[k + 1]->list.begin(), w[k + 1]->list.end());
			iters = std::max(iters, (l.items.size() + l.vars.size() - 1) / l.vars.size());
			ls.push_back(std::move(l));
		}
		auto* acc = Tcl_NewListObj(0, nullptr); Tcl_IncrRefCount(acc);
		for (size_t it = 0; it < iters; ++it) {
			for (auto& l : ls) for (size_t v = 0; v < l.vars.size(); ++v) {
				size_t idx = it * l.vars.size() + v;
				if (!setVarImpl(ip, l.vars[v], idx < l.items.size() ? l.items[idx] : Tcl_NewObj(), TCL_LEAVE_ERR_MSG)) { Tcl_DecrRefCount(acc); return TCL_ERROR; }
			}
			int rc = evalScript(ip, body);
			if (rc == TCL_CONTINUE) continue;
			if (rc == TCL_BREAK) break;
			if (rc != TCL_OK) { Tcl_DecrRefCount(acc); return rc; }
			Tcl_ListObjAppendElement(ip, acc, ip->result);
		}
		setResult(ip, acc); Tcl_DecrRefCount(acc);
		return TCL_OK;
	});
	def(interp, "apply", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2) return wrongArgs(ip, w, "lambdaExpr ?arg ...?");
		std::vector<std::string> lam; std::string err;
		if (!splitList(S(w[1]), lam, &err)) return error(ip, err);
		if (lam.size() < 2 || lam.size() > 3) return error(ip, "can't interpret \"" + std::string(S(w[1])) + "\" as a lambda expression");
		static int counter = 0;
		std::string ns = lam.size() == 3 ? normName(lam[2]) : "";
		std::string name = (ns.empty() ? "" : ns + "::") + "__apply" + std::to_string(++counter);
		auto* def = Tcl_NewListObj(0, nullptr); Tcl_IncrRefCount(def);
		Tcl_ListObjAppendElement(ip, def, Tcl_NewStringObj("proc", -1));
		std::string full = "::" + name;
		Tcl_ListObjAppendElement(ip, def, Tcl_NewStringObj(full.data(), Tcl_Size(full.size())));
		Tcl_ListObjAppendElement(ip, def, Tcl_NewStringObj(lam[0].data(), Tcl_Size(lam[0].size())));
		Tcl_ListObjAppendElement(ip, def, Tcl_NewStringObj(lam[1].data(), Tcl_Size(lam[1].size())));
		int rc = evalScript(ip, Tcl_GetString(def));
		Tcl_DecrRefCount(def);
		if (rc != TCL_OK) return rc;
		std::vector<Tcl_Obj*> call(w.begin() + 1, w.end());
		Tcl_Obj* nm = Tcl_NewStringObj(full.data(), Tcl_Size(full.size())); Tcl_IncrRefCount(nm);
		call[0] = nm;
		rc = invoke(ip, call);
		Tcl_DecrRefCount(nm);
		ip->commands.erase(name);
		g_procs.erase(name);
		return rc;
	});
	// binary: formatos a A c s S i I H h x (format) e a c s S i I H (scan)
	def(interp, "binary", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 3) return wrongArgs(ip, w, "option ?arg ...?");
		std::string_view sub = S(w[1]);
		std::string fmt(S(w[2]));
		auto count = [&](size_t& p, bool& star) {
			star = false; int c = -1;
			if (p < fmt.size() && fmt[p] == '*') { star = true; ++p; return 0; }
			if (p < fmt.size() && isdigit((unsigned char)fmt[p])) { c = 0; while (p < fmt.size() && isdigit((unsigned char)fmt[p])) c = c * 10 + (fmt[p++] - '0'); }
			return c;
		};
		if (sub == "format") {
			std::string out; size_t arg = 3;
			for (size_t p = 0; p < fmt.size();) {
				char t = fmt[p++]; if (isspace((unsigned char)t)) continue;
				bool star; int c = count(p, star);
				if (t == 'x') { out.append(star ? 0 : (c < 0 ? 1 : c), '\0'); continue; }
				if (arg >= w.size()) return error(ip, "not enough arguments for all format specifiers");
				Tcl_Obj* a = w[arg++];
				if (t == 'a' || t == 'A') {
					std::string s(S(a)); size_t len = star ? s.size() : (c < 0 ? 1 : c);
					s.resize(len, t == 'a' ? '\0' : ' '); out += s;
				} else if (t == 'H' || t == 'h') {
					std::string s(S(a)); size_t len = star ? s.size() : (c < 0 ? 1 : c);
					for (size_t k = 0; k < len; k += 2) {
						auto nib = [&](size_t i) { if (i >= s.size()) return 0; char ch = s[i]; return isdigit((unsigned char)ch) ? ch - '0' : (tolower(ch) - 'a' + 10); };
						int hi = nib(k), lo = k + 1 < len ? nib(k + 1) : 0;
						out += char(t == 'H' ? (hi << 4 | lo) : (lo << 4 | hi));
					}
				} else if (t == 'B' || t == 'b') {
					std::string s(S(a)); size_t len = star ? s.size() : (c < 0 ? 1 : c);
					for (size_t k = 0; k < len; k += 8) {
						int byte = 0;
						for (size_t j = 0; j < 8; ++j) {
							int bit = (k + j < len && k + j < s.size() && s[k + j] == '1') ? 1 : 0;
							byte |= bit << (t == 'B' ? 7 - j : j);
						}
						out += char(byte);
					}
				} else if (t == 'c' || t == 's' || t == 'S' || t == 'i' || t == 'I') {
					int size = t == 'c' ? 1 : (t == 's' || t == 'S') ? 2 : 4;
					bool big = t == 'S' || t == 'I';
					std::vector<Tcl_Obj*> vals;
					if (c < 0 && !star) vals.push_back(a);
					else { Tcl_Size n; if (Tcl_ListObjLength(ip, a, &n)) return TCL_ERROR; vals.assign(a->list.begin(), a->list.end()); if (!star && size_t(c) < vals.size()) vals.resize(c); }
					for (auto* v : vals) {
						Tcl_WideInt x; if (Tcl_GetWideIntFromObj(ip, v, &x)) return TCL_ERROR;
						for (int b = 0; b < size; ++b) out += char((x >> (8 * (big ? size - 1 - b : b))) & 0xff);
					}
				} else return error(ip, std::string("unsupported format type \"") + t + "\"");
			}
			Tcl_Obj* r = Tcl_NewStringObj(out.data(), Tcl_Size(out.size()));
			setResult(ip, r); return TCL_OK;
		}
		if (sub == "scan") {
			if (w.size() < 3) return wrongArgs(ip, w, "scan value formatString ?varName ...?");
			std::string data(S(w[2])); fmt = S(w[3 < w.size() ? 3 : 2]);
			size_t pos = 0, var = 4; int converted = 0;
			for (size_t p = 0; p < fmt.size();) {
				char t = fmt[p++]; if (isspace((unsigned char)t)) continue;
				bool uns = p < fmt.size() && fmt[p] == 'u'; if (uns) ++p;
				bool star; int c = count(p, star);
				if (t == 'x') { pos += star ? 0 : (c < 0 ? 1 : c); continue; }
				if (var >= w.size()) return error(ip, "not enough arguments for all format specifiers");
				Tcl_Obj* val = nullptr;
				if (t == 'a' || t == 'A') {
					size_t len = star ? data.size() - std::min(pos, data.size()) : (c < 0 ? 1 : c);
					if (pos + len > data.size()) break;
					val = Tcl_NewStringObj(data.data() + pos, Tcl_Size(len)); pos += len;
				} else if (t == 'B' || t == 'b') {
					size_t len = star ? (data.size() - std::min(pos, data.size())) * 8 : (c < 0 ? 1 : c);
					if (pos + (len + 7) / 8 > data.size()) break;
					std::string bits;
					for (size_t k = 0; k < len; ++k) {
						unsigned char b = data[pos + k / 8];
						bits += ((b >> (t == 'B' ? 7 - k % 8 : k % 8)) & 1) ? '1' : '0';
					}
					pos += (len + 7) / 8; val = Tcl_NewStringObj(bits.data(), Tcl_Size(bits.size()));
				} else if (t == 'H') {
					size_t len = star ? (data.size() - std::min(pos, data.size())) * 2 : (c < 0 ? 1 : c);
					if (pos + (len + 1) / 2 > data.size()) break;
					std::string h; static const char* hx = "0123456789abcdef";
					for (size_t k = 0; k < len; ++k) { unsigned char b = data[pos + k / 2]; h += hx[k % 2 ? b & 15 : b >> 4]; }
					pos += (len + 1) / 2; val = Tcl_NewStringObj(h.data(), Tcl_Size(h.size()));
				} else if (t == 'c' || t == 's' || t == 'S' || t == 'i' || t == 'I') {
					int size = t == 'c' ? 1 : (t == 's' || t == 'S') ? 2 : 4;
					bool big = t == 'S' || t == 'I';
					size_t n = (c < 0 && !star) ? 1 : star ? (data.size() - std::min(pos, data.size())) / size : size_t(c);
					if (pos + n * size > data.size()) break;
					auto one = [&]() {
						uint64_t x = 0;
						for (int b = 0; b < size; ++b) x |= uint64_t((unsigned char)data[pos + b]) << (8 * (big ? size - 1 - b : b));
						pos += size;
						int64_t sx = uns ? int64_t(x) : int64_t(x << (64 - 8 * size)) >> (64 - 8 * size);
						return Tcl_NewWideIntObj(sx);
					};
					if (c < 0 && !star) val = one();
					else { val = Tcl_NewListObj(0, nullptr); for (size_t k = 0; k < n; ++k) Tcl_ListObjAppendElement(ip, val, one()); }
				} else return error(ip, std::string("unsupported format type \"") + t + "\"");
				if (!setVarImpl(ip, std::string(S(w[var++])), val, TCL_LEAVE_ERR_MSG)) return TCL_ERROR;
				++converted;
			}
			setResult(ip, Tcl_NewWideIntObj(converted)); return TCL_OK;
		}
		return error(ip, "bad option \"" + std::string(sub) + "\": must be format or scan");
	});

	def(interp, "trace", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 3) return wrongArgs(ip, w, "option ?arg ...?");
		std::string_view sub = S(w[1]);
		// sintaxe antiga: trace variable|vdelete|vinfo name ops cmd
		if (sub == "variable" || sub == "vdelete") {
			if (w.size() != 5) return wrongArgs(ip, w, "variable name ops command");
		}
		bool add = sub == "add" || sub == "variable";
		bool remove = sub == "remove" || sub == "vdelete";
		bool info = sub == "info" || sub == "vinfo";
		size_t k = (sub == "add" || sub == "remove" || sub == "info") ? 2 : 1;
		std::string_view kind = S(w[k]);
		if (k == 2 && kind != "variable") return TCL_OK; // command/execution: nao suportado (ignorado)
		size_t a = k + 1; // nome
		if (a >= w.size()) return wrongArgs(ip, w, "variable name ?ops command?");
		std::string var(S(w[a]));
		auto [frame, resolved] = resolveVar(ip, var, 0);
		if (info) {
			auto* l = Tcl_NewListObj(0, nullptr);
			for (auto& t : g_scriptTraces) {
				if (t->var != resolved) continue;
				auto* e = Tcl_NewListObj(0, nullptr);
				std::string ops;
				if (t->ops & TCL_TRACE_READS) ops += "read ";
				if (t->ops & TCL_TRACE_WRITES) ops += "write ";
				if (t->ops & TCL_TRACE_UNSETS) ops += "unset ";
				Tcl_ListObjAppendElement(ip, e, Tcl_NewStringObj(ops.data(), Tcl_Size(ops.size())));
				Tcl_ListObjAppendElement(ip, e, Tcl_NewStringObj(t->cmd.data(), Tcl_Size(t->cmd.size())));
				Tcl_ListObjAppendElement(ip, l, e);
			}
			setResult(ip, l); return TCL_OK;
		}
		if (a + 2 >= w.size()) return wrongArgs(ip, w, "variable name ops command");
		int ops; if (traceOps(ip, S(w[a + 1]), ops)) return TCL_ERROR;
		std::string cmd(S(w[a + 2]));
		if (add) {
			auto t = std::make_unique<ScriptTrace>(ScriptTrace{resolved, cmd, ops});
			int flags = ops | (var.find("::") != std::string::npos ? TCL_GLOBAL_ONLY : 0);
			Tcl_TraceVar(ip, var.c_str(), flags, scriptTraceProc, t.get());
			g_scriptTraces.push_back(std::move(t));
			return TCL_OK;
		}
		if (remove) {
			for (auto it = g_scriptTraces.begin(); it != g_scriptTraces.end(); ++it) {
				if ((*it)->var == resolved && (*it)->cmd == cmd && (*it)->ops == ops) {
					Tcl_UntraceVar(ip, var.c_str(), ops | (var.find("::") != std::string::npos ? TCL_GLOBAL_ONLY : 0),
					               scriptTraceProc, it->get());
					g_scriptTraces.erase(it);
					break;
				}
			}
			return TCL_OK;
		}
		return error(ip, "bad option \"" + std::string(sub) + "\"");
	});

	def(interp, "interp", [](Tcl_Interp* ip, Words& w) {
		if (w.size() >= 2 && S(w[1]) == "alias") {
			if (w.size() < 4) return wrongArgs(ip, w, "alias srcPath srcCmd ?targetPath targetCmd ?arg ...??");
			std::string name = normName(S(w[3]));
			if (w.size() == 5 && S(w[4]).empty()) { ip->commands.erase(name); return TCL_OK; }
			if (w.size() < 6) return wrongArgs(ip, w, "alias srcPath srcCmd targetPath targetCmd ?arg ...?");
			std::vector<std::string> prefix;
			for (size_t k = 5; k < w.size(); ++k) prefix.emplace_back(S(w[k]));
			def(ip, name.c_str(), [prefix](Tcl_Interp* ip2, Words& cw) {
				std::vector<Tcl_Obj*> v;
				for (auto& p : prefix) { auto* o = Tcl_NewStringObj(p.data(), Tcl_Size(p.size())); Tcl_IncrRefCount(o); v.push_back(o); }
				size_t own = v.size();
				for (size_t k = 1; k < cw.size(); ++k) v.push_back(cw[k]);
				int r = invoke(ip2, v);
				for (size_t k = 0; k < own; ++k) Tcl_DecrRefCount(v[k]);
				return r;
			});
			setResultStr(ip, name);
			return TCL_OK;
		}
		return error(ip, "interp: only 'interp alias' is supported");
	});

	def(interp, "lsort", [](Tcl_Interp* ip, Words& w) {
		enum { ASCII, DICT, INT, REAL } mode = ASCII;
		bool dec = false, uniq = false, nocase = false; long index = -1;
		size_t k = 1;
		for (; k + 1 < w.size(); ++k) {
			std::string_view o = S(w[k]);
			if (o == "-ascii") mode = ASCII;
			else if (o == "-dictionary") mode = DICT;
			else if (o == "-integer") mode = INT;
			else if (o == "-real") mode = REAL;
			else if (o == "-decreasing") dec = true;
			else if (o == "-increasing") dec = false;
			else if (o == "-unique") uniq = true;
			else if (o == "-nocase") nocase = true;
			else if (o == "-index" && k + 2 < w.size()) index = std::atol(Tcl_GetString(w[++k]));
			else return error(ip, "bad option \"" + std::string(o) + "\"");
		}
		if (k != w.size() - 1) return wrongArgs(ip, w, "?options? list");
		std::vector<std::string> v; std::string err;
		if (!splitList(S(w[k]), v, &err)) return error(ip, err);
		auto key = [&](const std::string& e) -> std::string {
			if (index < 0) return e;
			std::vector<std::string> p; splitList(e, p, nullptr);
			return size_t(index) < p.size() ? p[index] : std::string();
		};
		auto cmp = [&](const std::string& a0, const std::string& b0) -> int {
			std::string a = key(a0), b = key(b0);
			switch (mode) {
			case INT: { int64_t x = 0, y = 0; parseInt(a, x); parseInt(b, y); return x < y ? -1 : x > y; }
			case REAL: { double x = 0, y = 0; parseDouble(a, x); parseDouble(b, y); return x < y ? -1 : x > y; }
			case DICT: return dictCompare(a, b);
			default:
				if (nocase) { for (auto& c : a) c = char(tolower((unsigned char)c)); for (auto& c : b) c = char(tolower((unsigned char)c)); }
				return a.compare(b) < 0 ? -1 : a.compare(b) > 0;
			}
		};
		std::stable_sort(v.begin(), v.end(), [&](auto& a, auto& b) { int c = cmp(a, b); return dec ? c > 0 : c < 0; });
		if (uniq) {
			std::vector<std::string> u;
			for (auto& e : v) if (u.empty() || cmp(u.back(), e) != 0) u.push_back(e); else u.back() = e;
			v.swap(u);
		}
		setResult(ip, listOf(ip, v)); return TCL_OK;
	});

	def(interp, "regexp", [](Tcl_Interp* ip, Words& w) {
		bool nocase = false, all = false, inl = false, indices = false; size_t k = 1;
		for (; k < w.size() && S(w[k]).starts_with("-"); ++k) {
			std::string_view o = S(w[k]);
			if (o == "--") { ++k; break; }
			if (o == "-nocase") nocase = true; else if (o == "-all") all = true;
			else if (o == "-inline") inl = true; else if (o == "-indices") indices = true;
			else return error(ip, "bad option \"" + std::string(o) + "\"");
		}
		if (w.size() < k + 2) return wrongArgs(ip, w, "?-option ...? exp string ?matchVar? ?subMatchVar ...?");
		std::regex re; if (!makeRegex(ip, std::string(S(w[k])), nocase, re)) return TCL_ERROR;
		std::string str(S(w[k + 1]));
		auto toObj = [&](const std::smatch& m, size_t g) -> Tcl_Obj* {
			if (indices) {
				auto* l = Tcl_NewListObj(0, nullptr);
				long s = m[g].matched ? long(m.position(g)) : -1, e = m[g].matched ? s + long(m.length(g)) - 1 : -1;
				Tcl_ListObjAppendElement(ip, l, Tcl_NewWideIntObj(s));
				Tcl_ListObjAppendElement(ip, l, Tcl_NewWideIntObj(e));
				return l;
			}
			std::string t = m[g].str();
			return Tcl_NewStringObj(t.data(), Tcl_Size(t.size()));
		};
		if (inl) {
			auto* l = Tcl_NewListObj(0, nullptr);
			for (auto it = std::sregex_iterator(str.begin(), str.end(), re); it != std::sregex_iterator(); ++it) {
				for (size_t g = 0; g < it->size(); ++g) Tcl_ListObjAppendElement(ip, l, toObj(*it, g));
				if (!all) break;
			}
			setResult(ip, l); return TCL_OK;
		}
		long count = 0; std::smatch last;
		for (auto it = std::sregex_iterator(str.begin(), str.end(), re); it != std::sregex_iterator(); ++it) {
			++count; last = *it;
			if (!all) break;
		}
		if (count) {
			for (size_t v = k + 2, g = 0; v < w.size(); ++v, ++g) {
				Tcl_Obj* val = g < last.size() ? toObj(last, g) : Tcl_NewStringObj("", 0);
				if (!setVarImpl(ip, std::string(S(w[v])), val, TCL_LEAVE_ERR_MSG)) return TCL_ERROR;
			}
		}
		setResult(ip, Tcl_NewWideIntObj(all ? count : (count ? 1 : 0))); return TCL_OK;
	});

	def(interp, "regsub", [](Tcl_Interp* ip, Words& w) {
		bool nocase = false, all = false; size_t k = 1;
		for (; k < w.size() && S(w[k]).starts_with("-"); ++k) {
			std::string_view o = S(w[k]);
			if (o == "--") { ++k; break; }
			if (o == "-nocase") nocase = true; else if (o == "-all") all = true;
			else return error(ip, "bad option \"" + std::string(o) + "\"");
		}
		if (w.size() != k + 3 && w.size() != k + 4) return wrongArgs(ip, w, "?-option ...? exp string subSpec ?varName?");
		std::regex re; if (!makeRegex(ip, std::string(S(w[k])), nocase, re)) return TCL_ERROR;
		std::string str(S(w[k + 1])), spec(S(w[k + 2])), fmt;
		// & e \\N do Tcl -> $& e $N do ECMAScript
		for (size_t i = 0; i < spec.size(); ++i) {
			char c = spec[i];
			if (c == '&') fmt += "$&";
			else if (c == '$') fmt += "$$";
			else if (c == '\\' && i + 1 < spec.size() && isdigit((unsigned char)spec[i + 1])) { fmt += '$'; fmt += spec[++i]; }
			else if (c == '\\' && i + 1 < spec.size()) fmt += spec[++i];
			else fmt += c;
		}
		long n = 0;
		for (auto it = std::sregex_iterator(str.begin(), str.end(), re); it != std::sregex_iterator(); ++it) { ++n; if (!all) break; }
		auto flags = all ? std::regex_constants::format_default : std::regex_constants::format_first_only;
		std::string out = std::regex_replace(str, re, fmt, flags);
		if (w.size() == k + 4) {
			if (!setVarImpl(ip, std::string(S(w[k + 3])), Tcl_NewStringObj(out.data(), Tcl_Size(out.size())), TCL_LEAVE_ERR_MSG)) return TCL_ERROR;
			setResult(ip, Tcl_NewWideIntObj(n));
		} else {
			setResultStr(ip, out);
		}
		return TCL_OK;
	});

	def(interp, "clock", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 2) return wrongArgs(ip, w, "subcommand ?arg ...?");
		std::string_view sub = S(w[1]);
		timeval tv{}; gettimeofday(&tv, nullptr);
		if (sub == "seconds") { setResult(ip, Tcl_NewWideIntObj(tv.tv_sec)); return TCL_OK; }
		if (sub == "milliseconds") { setResult(ip, Tcl_NewWideIntObj(Tcl_WideInt(tv.tv_sec) * 1000 + tv.tv_usec / 1000)); return TCL_OK; }
		if (sub == "microseconds" || sub == "clicks") { setResult(ip, Tcl_NewWideIntObj(Tcl_WideInt(tv.tv_sec) * 1000000 + tv.tv_usec)); return TCL_OK; }
		if (sub == "format" && w.size() >= 3) {
			int64_t t = 0; if (!parseInt(S(w[2]), t)) return error(ip, "expected integer but got \"" + std::string(S(w[2])) + "\"");
			std::string fmt = "%a %b %d %H:%M:%S %Y";
			for (size_t k = 3; k + 1 < w.size(); k += 2) if (S(w[k]) == "-format") fmt = S(w[k + 1]);
			time_t tt = time_t(t); struct tm tmv; gmtime_r(&tt, &tmv);
			char buf[256]; size_t n = strftime(buf, sizeof buf, fmt.c_str(), &tmv);
			setResultStr(ip, std::string_view(buf, n)); return TCL_OK;
		}
		return error(ip, "clock: unsupported subcommand \"" + std::string(sub) + "\"");
	});

	def(interp, "file", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 3) return wrongArgs(ip, w, "subcommand name ?arg ...?");
		std::string_view sub = S(w[1]);
		std::string p(S(w[2]));
		struct stat st;
		auto tail = [](const std::string& s) { auto q = s.find_last_of('/'); return q == std::string::npos ? s : s.substr(q + 1); };
		if (sub == "exists") { setResult(ip, Tcl_NewBooleanObj(stat(p.c_str(), &st) == 0)); return TCL_OK; }
		if (sub == "isfile") { setResult(ip, Tcl_NewBooleanObj(stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode))); return TCL_OK; }
		if (sub == "isdirectory") { setResult(ip, Tcl_NewBooleanObj(stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode))); return TCL_OK; }
		if (sub == "size") {
			if (stat(p.c_str(), &st) != 0) return error(ip, "could not read \"" + p + "\": no such file or directory");
			setResult(ip, Tcl_NewWideIntObj(Tcl_WideInt(st.st_size))); return TCL_OK;
		}
		if (sub == "mtime") {
			if (stat(p.c_str(), &st) != 0) return error(ip, "could not read \"" + p + "\": no such file or directory");
			setResult(ip, Tcl_NewWideIntObj(Tcl_WideInt(st.st_mtime))); return TCL_OK;
		}
		if (sub == "join") {
			std::string r;
			for (size_t k = 2; k < w.size(); ++k) {
				std::string part(S(w[k]));
				if (part.starts_with("/")) r = part;
				else if (r.empty() || r.ends_with("/")) r += part;
				else r += "/" + part;
			}
			setResultStr(ip, r); return TCL_OK;
		}
		if (sub == "tail") { setResultStr(ip, tail(p)); return TCL_OK; }
		if (sub == "dirname") {
			auto q = p.find_last_of('/');
			setResultStr(ip, q == std::string::npos ? "." : q == 0 ? "/" : p.substr(0, q)); return TCL_OK;
		}
		if (sub == "extension" || sub == "rootname") {
			std::string t = tail(p); auto d = t.find_last_of('.');
			if (sub == "extension") setResultStr(ip, d == std::string::npos ? "" : t.substr(d));
			else setResultStr(ip, d == std::string::npos ? p : p.substr(0, p.size() - (t.size() - d)));
			return TCL_OK;
		}
		if (sub == "nativename") { setResultStr(ip, p); return TCL_OK; }
		if (sub == "normalize") {
			// resolve "." e ".." (sem links simbolicos no FatFs)
			bool abs = !p.empty() && p[0] == '/';
			std::vector<std::string> parts; std::string cur;
			for (size_t i = 0; i <= p.size(); ++i) {
				if (i == p.size() || p[i] == '/') {
					if (cur == "..") { if (!parts.empty() && parts.back() != "..") parts.pop_back(); else if (!abs) parts.push_back(cur); }
					else if (!cur.empty() && cur != ".") parts.push_back(cur);
					cur.clear();
				} else cur += p[i];
			}
			std::string r = abs ? "/" : "";
			for (size_t i = 0; i < parts.size(); ++i) { if (i) r += '/'; r += parts[i]; }
			if (r.empty()) r = ".";
			setResultStr(ip, r); return TCL_OK;
		}
		if (sub == "mkdir") {
			for (size_t k = 2; k < w.size(); ++k) {
				std::string d(S(w[k])), cur;
				for (size_t i = 0; i <= d.size(); ++i) {
					if (i == d.size() || (d[i] == '/' && i)) { if (!cur.empty() && stat(cur.c_str(), &st) != 0) mkdir(cur.c_str(), 0755); }
					if (i < d.size()) cur += d[i];
				}
			}
			return TCL_OK;
		}
		if (sub == "delete") {
			for (size_t k = 2; k < w.size(); ++k) {
				std::string f(S(w[k]));
				if (f == "-force" || f == "--") continue;
				if (stat(f.c_str(), &st) == 0 && (S_ISDIR(st.st_mode) ? rmdir(f.c_str()) : unlink(f.c_str())) != 0)
					return error(ip, "error deleting \"" + f + "\"");
			}
			return TCL_OK;
		}
		if (sub == "copy" && w.size() >= 4) {
			size_t k = 2; while (k < w.size() && (S(w[k]) == "-force" || S(w[k]) == "--")) ++k;
			if (k + 1 >= w.size()) return wrongArgs(ip, w, "copy ?-force? source target");
			std::string src(S(w[k])), dst(S(w[k + 1]));
			struct stat ds;
			if (stat(dst.c_str(), &ds) == 0 && S_ISDIR(ds.st_mode)) dst += "/" + tail(src);
			FILE* in = fopen(src.c_str(), "rb");
			if (!in) return error(ip, "error copying \"" + src + "\": no such file or directory");
			FILE* out = fopen(dst.c_str(), "wb");
			if (!out) { fclose(in); return error(ip, "error copying \"" + src + "\" to \"" + dst + "\""); }
			char buf[4096]; size_t n;
			while ((n = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, n, out);
			fclose(in); fclose(out);
			return TCL_OK;
		}
		if (sub == "rename" && w.size() >= 4) {
			size_t k = 2; while (k < w.size() && (S(w[k]) == "-force" || S(w[k]) == "--")) ++k;
			if (k + 1 >= w.size()) return wrongArgs(ip, w, "rename ?-force? source target");
			if (rename(Tcl_GetString(w[k]), Tcl_GetString(w[k + 1])) != 0) return error(ip, "error renaming \"" + std::string(S(w[k])) + "\"");
			return TCL_OK;
		}
		return error(ip, "file: unsupported subcommand \"" + std::string(sub) + "\"");
	});

	def(interp, "glob", [](Tcl_Interp* ip, Words& w) {
		bool nocomplain = false, tails = false; std::string dir, types; size_t k = 1;
		for (; k < w.size() && S(w[k]).starts_with("-"); ++k) {
			std::string_view o = S(w[k]);
			if (o == "--") { ++k; break; }
			if (o == "-nocomplain") nocomplain = true;
			else if (o == "-tails") tails = true;
			else if ((o == "-directory" || o == "-dir") && k + 1 < w.size()) dir = S(w[++k]);
			else if (o == "-types" && k + 1 < w.size()) types = S(w[++k]);
			else return error(ip, "bad option \"" + std::string(o) + "\"");
		}
		std::vector<std::string> out;
		for (; k < w.size(); ++k) {
			std::string pat(S(w[k]));
			if (!dir.empty()) pat = dir + (dir.ends_with("/") ? "" : "/") + pat;
			auto q = pat.find_last_of('/');
			std::string d = q == std::string::npos ? "." : (q == 0 ? "/" : pat.substr(0, q));
			std::string fp = q == std::string::npos ? pat : pat.substr(q + 1);
			if (DIR* dp = opendir(d.c_str())) {
				std::vector<std::string> found;
				while (dirent* e = readdir(dp)) {
					std::string n = e->d_name;
					if (n == "." || n == "..") continue;
					if (!globMatch(fp.c_str(), n.c_str())) continue;
					std::string full = q == std::string::npos ? n : (d == "/" ? "/" + n : d + "/" + n);
					if (!types.empty()) {
						struct stat st; bool isDir = stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
						if ((types.find('d') != std::string::npos) != isDir) continue;
					}
					found.push_back(tails ? n : full);
				}
				closedir(dp);
				std::sort(found.begin(), found.end());
				out.insert(out.end(), found.begin(), found.end());
			}
		}
		if (out.empty() && !nocomplain) return error(ip, "no files matched glob pattern");
		setResult(ip, listOf(ip, out)); return TCL_OK;
	});

	def(interp, "array", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 3) return wrongArgs(ip, w, "subcommand arrayName ?arg ...?");
		std::string_view sub = S(w[1]);
		std::string arr(S(w[2]));
		auto [f, base] = resolveVar(ip, arr, 0);
		std::string prefix = base + "(";
		std::string pat = w.size() > 3 ? std::string(S(w[3])) : "*";
		std::vector<std::pair<std::string, Tcl_Obj*>> elems;
		for (auto& [n, v] : f->vars) {
			if (n.size() > prefix.size() && n.compare(0, prefix.size(), prefix) == 0 && n.back() == ')' && v.value) {
				std::string key = n.substr(prefix.size(), n.size() - prefix.size() - 1);
				elems.push_back({key, v.value});
			}
		}
		if (sub == "exists") { setResult(ip, Tcl_NewBooleanObj(!elems.empty())); return TCL_OK; }
		if (sub == "size") { setResult(ip, Tcl_NewWideIntObj(Tcl_WideInt(elems.size()))); return TCL_OK; }
		if (sub == "names") {
			std::vector<std::string> v;
			for (auto& [key, o] : elems) if (globMatch(pat.c_str(), key.c_str())) v.push_back(key);
			setResult(ip, listOf(ip, v)); return TCL_OK;
		}
		if (sub == "get") {
			auto* l = Tcl_NewListObj(0, nullptr);
			for (auto& [key, o] : elems) {
				if (!globMatch(pat.c_str(), key.c_str())) continue;
				Tcl_ListObjAppendElement(ip, l, Tcl_NewStringObj(key.data(), Tcl_Size(key.size())));
				Tcl_ListObjAppendElement(ip, l, o);
			}
			setResult(ip, l); return TCL_OK;
		}
		if (sub == "set" && w.size() == 4) {
			std::vector<std::string> kv; std::string err;
			if (!splitList(S(w[3]), kv, &err)) return error(ip, err);
			if (kv.size() % 2) return error(ip, "list must have an even number of elements");
			for (size_t i = 0; i < kv.size(); i += 2)
				if (!setVarImpl(ip, arr + "(" + kv[i] + ")", Tcl_NewStringObj(kv[i + 1].data(), Tcl_Size(kv[i + 1].size())), TCL_LEAVE_ERR_MSG)) return TCL_ERROR;
			return TCL_OK;
		}
		if (sub == "unset") {
			for (auto& [key, o] : elems) if (globMatch(pat.c_str(), key.c_str())) Tcl_UnsetVar(ip, (arr + "(" + key + ")").c_str(), 0);
			return TCL_OK;
		}
		return error(ip, "array: unsupported subcommand \"" + std::string(sub) + "\"");
	});

	def(interp, "scan", [](Tcl_Interp* ip, Words& w) {
		if (w.size() < 3) return wrongArgs(ip, w, "string format ?varName ...?");
		std::string s(S(w[1])), fmt(S(w[2]));
		std::vector<std::string> vals;
		size_t i = 0;
		for (size_t f = 0; f < fmt.size(); ++f) {
			if (isspace((unsigned char)fmt[f])) { while (i < s.size() && isspace((unsigned char)s[i])) ++i; continue; }
			if (fmt[f] != '%') { if (i < s.size() && s[i] == fmt[f]) { ++i; continue; } break; }
			++f;
			while (f < fmt.size() && isdigit((unsigned char)fmt[f])) ++f;
			if (f >= fmt.size()) break;
			char c = fmt[f];
			if (c != 'c') while (i < s.size() && isspace((unsigned char)s[i])) ++i;
			if (i >= s.size()) break;
			size_t st = i;
			if (c == 'd') { if (s[i] == '-' || s[i] == '+') ++i; while (i < s.size() && isdigit((unsigned char)s[i])) ++i; }
			else if (c == 'x') { while (i < s.size() && isxdigit((unsigned char)s[i])) ++i; }
			else if (c == 'f' || c == 'g' || c == 'e') { while (i < s.size() && (isdigit((unsigned char)s[i]) || strchr("+-.eE", s[i]))) ++i; }
			else if (c == 's') { while (i < s.size() && !isspace((unsigned char)s[i])) ++i; }
			else if (c == 'c') { vals.push_back(std::to_string((unsigned char)s[i++])); continue; }
			else break;
			if (i == st) break;
			std::string tok = s.substr(st, i - st);
			if (c == 'x') tok = std::to_string(std::strtoll(tok.c_str(), nullptr, 16));
			vals.push_back(tok);
		}
		if (w.size() == 3) { setResult(ip, listOf(ip, vals)); return TCL_OK; }
		size_t n = 0;
		for (size_t v = 3; v < w.size() && n < vals.size(); ++v, ++n)
			if (!setVarImpl(ip, std::string(S(w[v])), Tcl_NewStringObj(vals[n].data(), Tcl_Size(vals[n].size())), TCL_LEAVE_ERR_MSG)) return TCL_ERROR;
		setResult(ip, Tcl_NewWideIntObj(Tcl_WideInt(n))); return TCL_OK;
	});
}
