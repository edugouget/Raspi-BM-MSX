// MSXPi - login em redes com portal de acesso (ver portal.h)
//
// Pede por HTTP comum uma pagina de resposta conhecida. Se vier outra coisa, e a
// pagina de login do portal: o formulario dela e lido, os campos sao perguntados
// na tela e enviados. Testado com o formato do pfSense; paginas que dependem de
// JavaScript nao funcionam.
#include "portal.h"
#include "config.h"
#include "http.h"
#include "network.h"
#include "sdcache.h"

#include <fatfs/ff.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

using namespace txt;

namespace {

const char* const kProbe = "http://detectportal.firefox.com/success.txt";
const char* const kFile = MSXPI_USER "/portal.txt";

using Attrs = std::map<std::string, std::string>;
struct Field { std::string name, value, type, label; };
struct Form { std::string action; bool post = false, terms = false; std::vector<Field> fields; };

std::string low(std::string s) { for (auto& c : s) c = char(tolower((unsigned char)c)); return s; }

std::string entities(const std::string& s)
{
	static const std::pair<const char*, const char*> k[] = {{"&amp;", "&"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&#039;", "'"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&#x2F;", "/"}};
	std::string o;
	for (size_t i = 0; i < s.size();) {
		bool hit = false;
		if (s[i] == '&') for (auto& e : k) if (s.compare(i, strlen(e.first), e.first) == 0) { o += e.second; i += strlen(e.first); hit = true; break; }
		if (!hit) o += s[i++];
	}
	return o;
}

// le a etiqueta que comeca em h[p] == '<'; deixa p depois do '>'
std::string readTag(const std::string& h, size_t& p, Attrs& at)
{
	at.clear();
	size_t i = p + 1;
	auto space = [&] { while (i < h.size() && isspace((unsigned char)h[i])) i++; };
	size_t s = i;
	while (i < h.size() && !isspace((unsigned char)h[i]) && h[i] != '>') i++;
	std::string name = low(h.substr(s, i - s));
	for (;;) {
		space();
		if (i >= h.size()) break;
		if (h[i] == '>') { i++; break; }
		if (h[i] == '/') { i++; continue; }
		s = i;
		while (i < h.size() && !isspace((unsigned char)h[i]) && h[i] != '=' && h[i] != '>') i++;
		if (i == s) { i++; continue; }
		std::string key = low(h.substr(s, i - s)), val;
		space();
		if (i < h.size() && h[i] == '=') {
			i++; space();
			if (i < h.size() && (h[i] == '"' || h[i] == '\'')) {
				size_t e = h.find(h[i], i + 1);
				if (e == std::string::npos) e = h.size();
				val = h.substr(i + 1, e - i - 1);
				i = std::min(e + 1, h.size());
			} else {
				s = i;
				while (i < h.size() && !isspace((unsigned char)h[i]) && h[i] != '>') i++;
				val = h.substr(s, i - s);
			}
		}
		at.emplace(key, entities(val));
	}
	p = i;
	return name;
}

std::string labelOf(const Field& f, const std::string& placeholder)
{
	std::string n = low(f.name);
	if (n.find("voucher") != std::string::npos) return "Voucher (vazio se nao tiver)";
	if (f.type == "password") return "Senha";
	if (n.find("user") != std::string::npos || n.find("login") != std::string::npos) return "Usuario";
	if (n.find("mail") != std::string::npos) return "E-mail";
	return (placeholder.empty() ? f.name : placeholder).substr(0, 40);
}

// formulario com senha, ou o primeiro que houver
bool findForm(const std::string& page, const std::string& url, Form& out)
{
	std::string h = page;
	for (const auto& [a, b] : {std::pair<std::string, std::string>{"<!--", "-->"}, {"<script", "</script"}}) {
		std::string l = low(h);
		for (size_t p = 0; (p = l.find(a, p)) != std::string::npos;) {
			size_t e = l.find(b, p);
			size_t n = e == std::string::npos ? std::string::npos : e + b.size() - p;
			h.erase(p, n); l.erase(p, n);
		}
	}
	bool have = false, in = false, best = false, submit = false;
	Form f;
	auto finish = [&] {
		if (in && !f.fields.empty()) {
			bool pass = std::any_of(f.fields.begin(), f.fields.end(), [](const Field& x) { return x.type == "password"; });
			if (!have || (pass && !best)) { out = f; have = true; best = pass; }
		}
		in = false;
	};
	Attrs at;
	for (size_t p = 0; (p = h.find('<', p)) != std::string::npos;) {
		std::string t = readTag(h, p, at);
		if (t == "form") {
			finish();
			f = Form(); in = true; submit = false;
			f.action = at["action"].empty() ? url : url_resolve(url, at["action"]);
			f.post = low(at["method"]) == "post";
		} else if (t == "/form") finish();
		else if (in && (t == "input" || t == "button")) {
			Field x{at["name"], at["value"], low(at["type"]), ""};
			if (x.type.empty()) x.type = t == "button" ? "submit" : "text";
			if (x.type == "checkbox") { f.terms = true; if (x.value.empty()) x.value = "on"; }
			if (x.name.empty() || x.type == "reset" || x.type == "button" || x.type == "image" || x.type == "file") continue;
			if (x.type == "radio" && !at.count("checked")) continue;
			if (x.type == "submit") { if (submit) continue; submit = true; } // so o primeiro botao
			x.label = labelOf(x, at["placeholder"]);
			f.fields.push_back(x);
		}
	}
	finish();
	return have;
}

bool visible(const Field& f)
{
	return f.type != "hidden" && f.type != "submit" && f.type != "checkbox" && f.type != "radio";
}

std::string formEncode(const std::string& s)
{
	std::string o;
	for (unsigned char c : s) {
		if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '*') o += char(c);
		else if (c == ' ') o += '+';
		else { char b[4]; snprintf(b, sizeof b, "%%%02X", c); o += b; }
	}
	return o;
}

// ---- dados salvos: so valem para a mesma rede E o mesmo servidor de login
std::string keyOf(const Form& f)
{
	Url u;
	u.Parse(f.action);
	return net_wifi_ssid() + "|" + (u.https ? "https://" : "http://") + u.host + ":" + std::to_string(u.port);
}

struct Saved { std::string key; std::vector<std::pair<std::string, std::string>> vals; };

std::vector<Saved> loadSaved()
{
	std::vector<Saved> v;
	FILE* f = fopen(kFile, "r");
	if (!f) return v;
	char line[512];
	while (fgets(line, sizeof line, f)) {
		std::string l = line;
		while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
		size_t e;
		if (l.compare(0, 7, "portal=") == 0) v.push_back({l.substr(7), {}});
		else if (l.compare(0, 6, "campo=") == 0 && !v.empty() && (e = l.find('=', 6)) != std::string::npos)
			v.back().vals.push_back({l.substr(6, e - 6), l.substr(e + 1)});
	}
	fclose(f);
	return v;
}

bool saveForm(const Form& fm)
{
	auto v = loadSaved();
	std::string key = keyOf(fm);
	v.erase(std::remove_if(v.begin(), v.end(), [&](const Saved& s) { return s.key == key; }), v.end());
	Saved n{key, {}};
	for (auto& x : fm.fields) if (visible(x)) n.vals.push_back({x.name, x.value});
	v.insert(v.begin(), n);
	f_mkdir(MSXPI_USER);
	FILE* f = fopen(kFile, "w");
	if (!f) return false;
	fprintf(f, "# Logins dos portais de acesso das redes (gravados pelo MSXPi; pode apagar).\n");
	for (auto& s : v) {
		fprintf(f, "\nportal=%s\n", s.key.c_str());
		for (auto& c : s.vals) fprintf(f, "campo=%s=%s\n", c.first.c_str(), c.second.c_str());
	}
	bool ok = fclose(f) == 0;
	sdcache_flush();
	return ok;
}

struct Session
{
	Screen& scr;
	KeyIn& keys;

	void Line(const std::string& m, uint16_t c = YELLOW)
	{
		scr.FillRow(scr.Rows() - 2, BAR);
		scr.Text(1, scr.Rows() - 2, m, c, BAR);
	}
	// page: corpo recebido (qualquer status). false = sem resposta
	bool Get(const std::string& url, const std::string* post, std::string& page, HttpReply& re)
	{
		for (;;) {
			page.clear();
			HttpRequest rq;
			rq.url = url;
			if (post) { rq.isPost = true; rq.post = *post; }
			rq.anyStatus = rq.quick = true;
			rq.poll = [&](uint64_t, uint64_t) {
				int sc;
				while ((sc = keys.Next()) >= 0) if (sc == K_ESC) return false;
				return true;
			};
			rq.sink = [&](const uint8_t* p, size_t n) { page.append(reinterpret_cast<const char*>(p), n); return page.size() < (1u << 20); };
			if (http_get(rq, re)) return true;
			if (!re.badCert) return false;
			// portais costumam usar certificado proprio
			if (Ask(scr, keys, "O certificado do portal " + re.certHost + " nao e reconhecido. Continuar assim mesmo? (S/N)", "sn") != 's') { re.cancelled = true; return false; }
			http_trust_host(re.certHost);
		}
	}
	// 1 = internet livre, 0 = portal (page/re), -1 = sem resposta
	int Probe(std::string& page, HttpReply& re)
	{
		if (!Get(kProbe, nullptr, page, re)) return -1;
		return re.status == 200 && page.compare(0, 7, "success") == 0 ? 1 : 0;
	}
};

} // namespace

Portal PortalCheck(Screen& scr, KeyIn& keys, std::string* why)
{
	Session s{scr, keys};
	s.Line("Verificando se a rede pede login...");
	std::string page;
	HttpReply re;
	int r = s.Probe(page, re);
	if (r < 0 && re.cancelled) { *why = "cancelado"; return Portal::Refused; }
	if (r != 0) return Portal::Online;

	bool triedSaved = false;
	std::string note;
	for (;;) {
		Form f;
		Url u;
		u.Parse(re.url);
		if (!findForm(page, re.url, f)) {
			http_log("portal sem formulario em " + u.host);
			*why = "a rede pede login em " + u.host + ", numa pagina que o MSXPi nao sabe usar. Libere o MAC " + net_mac() + " no roteador";
			return Portal::Refused;
		}
		bool fromSaved = false;
		if (!triedSaved) {
			triedSaved = true;
			std::string key = keyOf(f);
			for (auto& sv : loadSaved()) if (sv.key == key) {
				fromSaved = true;
				for (auto& x : f.fields) for (auto& c : sv.vals) if (visible(x) && x.name == c.first) x.value = c.second;
			}
		}
		bool any = false;
		if (!fromSaved) {
			for (auto& x : f.fields) {
				if (!visible(x)) continue;
				s.Line(note.empty() ? "Esta rede pede login (portal " + u.host + "). Esc cancela." : note, note.empty() ? YELLOW : RED);
				any = true;
				std::u32string v = fromUtf8(x.value);
				if (!PromptLine(scr, keys, x.label + ": ", v, x.type == "password")) { *why = "login na rede cancelado"; return Portal::Refused; }
				x.value = toUtf8(v);
			}
			if ((f.terms || !any) && Ask(scr, keys, "O portal " + u.host + " pede para aceitar os termos de uso da rede. Aceitar? (S/N)", "sn") != 's') {
				*why = "termos da rede nao aceitos";
				return Portal::Refused;
			}
		}
		std::string data;
		for (auto& x : f.fields) data += (data.empty() ? "" : "&") + formEncode(x.name) + "=" + formEncode(x.value);
		s.Line(fromSaved ? "Entrando na rede com o login salvo..." : "Entrando na rede...");
		std::string ans, next = f.action;
		HttpReply ra;
		if (!f.post) next = next.substr(0, next.find('?')) + "?" + data;
		bool sent = s.Get(next, f.post ? &data : nullptr, ans, ra);
		if (ra.cancelled) { *why = "cancelado"; return Portal::Refused; }
		// o que vale e a internet responder, nao a pagina devolvida
		r = -1;
		for (int i = 0; i < 3 && r != 1; ++i) {
			for (uint64_t end = nowMs() + 700; nowMs() < end;) idle();
			r = s.Probe(page, re);
			if (re.cancelled) { *why = "cancelado"; return Portal::Refused; }
		}
		if (r == 1) {
			http_log("portal: login aceito");
			if (any && Ask(scr, keys, "Login aceito. Salvar neste cartao para entrar sozinho? Fica em texto, sem protecao. (S/N)", "sn") == 's' && !saveForm(f))
				Ask(scr, keys, "Nao foi possivel gravar o login no cartao. Aperte Esc.", "");
			return Portal::LoggedIn;
		}
		http_log("portal: login recusado");
		if (r < 0) { *why = "o portal da rede nao respondeu" + (sent ? std::string() : ": " + ra.error); return Portal::Refused; }
		note = fromSaved ? "O login salvo nao foi aceito. Digite de novo (Esc cancela)." : "Login nao aceito pelo portal. Tente de novo (Esc cancela).";
	}
}
