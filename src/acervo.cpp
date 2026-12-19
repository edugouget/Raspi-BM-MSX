// MSXPi - navegador de acervos na internet (ver acervo.h)
//
// Le as paginas de listagem de pastas do servidor (Abyss/File-Hunter, Apache,
// nginx...) e baixa um arquivo por vez, como pedem as regras do File-Hunter:
// nada de conexoes paralelas nem de copiar pastas inteiras. As paginas ja vistas
// ficam na memoria, e a busca usa o indice do servidor (allfiles.txt), guardado
// no cartao para nao ser baixado a cada busca.
#include "acervo.h"
#include "config.h"
#include "editor.h"
#include "http.h"
#include "kernel.h"
#include "menu.h"
#include "network.h"
#include "portal.h"
#include "sdcache.h"
#include "textscreen.h"

#include <fatfs/ff.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace txt;

namespace {

const char* const kIndexFile = MSXPI_USER "/acervo-indice.txt";
constexpr size_t kMaxResults = 3000;

struct Item {
	std::string name;    // UTF-8
	std::string url;
	std::string where;   // pasta (so nos resultados da busca)
	std::string size;
	bool dir = false, marked = false, have = false;
};

struct Page {
	std::string url;     // "" = resultados de busca
	std::string title;
	std::vector<Item> items;
	size_t cur = 0, top = 0;
};

// minusculas, incluindo as letras acentuadas do Latin-1 em UTF-8
std::string fold(const std::string& s)
{
	std::string o = s;
	for (size_t i = 0; i < o.size(); ++i) {
		unsigned char c = (unsigned char)o[i];
		if (c >= 'A' && c <= 'Z') o[i] = char(c + 32);
		else if (c == 0xC3 && i + 1 < o.size()) {
			unsigned char d = (unsigned char)o[++i];
			if (d >= 0x80 && d <= 0x9E && d != 0x97) o[i] = char(d + 0x20);
		}
	}
	return o;
}

std::string bytes(uint64_t n)
{
	char b[32];
	if (n < 1024) snprintf(b, sizeof b, "%u B", unsigned(n));
	else if (n < 1024 * 1024) snprintf(b, sizeof b, "%.1f KB", double(n) / 1024);
	else snprintf(b, sizeof b, "%.1f MB", double(n) / 1048576);
	return b;
}

std::string extOf(const std::string& n)
{
	size_t d = n.rfind('.');
	return d == std::string::npos || d < n.rfind('/') + 1 ? "" : fold(n.substr(d + 1));
}

// nome que o FAT aceita, na pagina de codigo do FatFs
std::string localName(const std::string& utf8)
{
	std::u32string u = fromUtf8(utf8), o;
	for (char32_t c : u) o += c < 32 || (c < 128 && strchr("\"*:<>?|/\\", int(c))) ? U'_' : c;
	while (!o.empty() && (o.back() == U'.' || o.back() == U' ')) o.pop_back();
	if (o.size() > 200) { // mantem a extensao
		size_t d = o.rfind(U'.');
		std::u32string ext = d != std::u32string::npos && o.size() - d < 8 ? o.substr(d) : U"";
		o = o.substr(0, 200 - ext.size()) + ext;
	}
	if (o.empty()) o = U"arquivo";
	return toOem(o);
}

// ---------------------------------------------------------------- HTML
std::string htmlDecode(const std::string& s)
{
	std::string o;
	for (size_t i = 0; i < s.size(); ++i) {
		size_t e;
		if (s[i] != '&' || (e = s.find(';', i)) == std::string::npos || e - i > 10) { o += s[i]; continue; }
		std::string n = s.substr(i + 1, e - i - 1);
		char32_t c = 0;
		if (n == "amp") c = '&'; else if (n == "lt") c = '<'; else if (n == "gt") c = '>';
		else if (n == "quot") c = '"'; else if (n == "apos") c = '\''; else if (n == "nbsp") c = ' ';
		else if (n.size() > 1 && n[0] == '#')
			c = char32_t(n[1] == 'x' || n[1] == 'X' ? strtoul(n.c_str() + 2, nullptr, 16) : strtoul(n.c_str() + 1, nullptr, 10));
		if (!c) { o += s[i]; continue; }
		o += toUtf8(std::u32string(1, c));
		i = e;
	}
	return o;
}

// tamanho escrito depois do nome: "18.63 KB", "74K", "75523"
std::string sizeFrom(const std::string& html)
{
	std::string t;
	bool tag = false;
	for (char c : html) {
		if (c == '<') { tag = true; t += ' '; }
		else if (c == '>') tag = false;
		else if (!tag) t += c == '\n' || c == '\r' || c == '\t' ? ' ' : c;
	}
	std::vector<std::string> w;
	size_t p = 0;
	while (p < t.size()) {
		size_t a = t.find_first_not_of(' ', p);
		if (a == std::string::npos) break;
		size_t e = t.find(' ', a);
		w.push_back(t.substr(a, e == std::string::npos ? std::string::npos : e - a));
		if (e == std::string::npos) break;
		p = e;
	}
	std::string last;
	for (size_t i = 0; i < w.size(); ++i) {
		char* end = nullptr;
		double v = strtod(w[i].c_str(), &end);
		if (end == w[i].c_str() || v < 0) continue;
		std::string unit = end;
		if (unit.empty() && i + 1 < w.size()) {
			std::string n = fold(w[i + 1]);
			if (n == "b" || n == "bytes" || n == "kb" || n == "mb" || n == "gb" || n == "kib" || n == "mib" || n == "gib") return w[i] + " " + w[i + 1];
		}
		unit = fold(unit);
		if (unit == "k" || unit == "m" || unit == "g" || unit == "kb" || unit == "mb" || unit == "gb") {
			unit = unit.substr(0, 1);
			return w[i].substr(0, size_t(end - w[i].c_str())) + " " + char(toupper(unit[0])) + "B";
		}
		if (unit.empty() && w[i].find_first_not_of("0123456789") == std::string::npos) last = bytes(strtoull(w[i].c_str(), nullptr, 10));
	}
	return last;
}

// procura 'what' (minusculas) sem diferenciar maiusculas
size_t findNoCase(const std::string& s, const char* what, size_t from)
{
	size_t n = strlen(what);
	for (size_t i = from; i + n <= s.size(); ++i) {
		size_t k = 0;
		while (k < n && char(tolower((unsigned char)s[i + k])) == what[k]) ++k;
		if (k == n) return i;
	}
	return std::string::npos;
}

// Links da pagina que ficam logo abaixo da pasta 'base'
std::vector<Item> parseListing(const std::string& html, const std::string& finalUrl)
{
	std::vector<Item> out;
	std::string base = finalUrl.substr(0, finalUrl.find('?'));
	base.erase(base.rfind('/') + 1);
	std::string baseDec = url_decode(base);
	std::set<std::string> seen;
	size_t p = findNoCase(html, "<a", 0);
	while (p != std::string::npos) {
		size_t gt = html.find('>', p);
		if (gt == std::string::npos) break;
		size_t next = findNoCase(html, "<a", gt);
		std::string tag = html.substr(p, gt - p);
		size_t nextP = next;
		p = nextP;
		if (tag.size() < 3 || !isspace((unsigned char)tag[2])) continue;
		size_t h = findNoCase(tag, "href", 0);
		if (h == std::string::npos) continue;
		h = tag.find('=', h);
		if (h == std::string::npos) continue;
		h = tag.find_first_not_of(" \t\r\n", h + 1);
		if (h == std::string::npos) continue;
		char q = tag[h];
		std::string ref = q == '"' || q == '\'' ? tag.substr(h + 1, tag.find(q, h + 1) == std::string::npos ? std::string::npos : tag.find(q, h + 1) - h - 1)
		                                        : tag.substr(h, tag.find_first_of(" \t\r\n", h) - h);
		ref = htmlDecode(ref);
		if (ref.empty() || ref[0] == '#' || ref.find('?') != std::string::npos) continue;
		std::string low = fold(ref.substr(0, 12));
		if (low.compare(0, 7, "mailto:") == 0 || low.compare(0, 11, "javascript:") == 0) continue;
		std::string u = url_resolve(finalUrl, ref), dec = url_decode(u);
		if (dec.size() <= baseDec.size() || dec.compare(0, baseDec.size(), baseDec) != 0) continue;
		Item it;
		it.name = dec.substr(baseDec.size());
		if (it.name.back() == '/') { it.dir = true; it.name.pop_back(); }
		if (it.name.empty() || it.name.find('/') != std::string::npos || !seen.insert(it.name).second) continue;
		it.url = u;
		if (!it.dir) {
			size_t end = findNoCase(html.substr(gt + 1, 1200), "</a", 0);
			if (end != std::string::npos) {
				size_t from = gt + 1 + end;
				size_t to = std::min(next == std::string::npos ? html.size() : next, from + 400);
				it.size = sizeFrom(html.substr(from, to - from));
			}
		}
		out.push_back(std::move(it));
	}
	std::stable_sort(out.begin(), out.end(), [](const Item& a, const Item& b) { return a.dir > b.dir; });
	return out;
}

// ---------------------------------------------------------------- navegador
class Browser
{
public:
	void Run(MenuHost& h);

private:
	MenuHost* host = nullptr;
	Screen scr;
	KeyIn keys;
	std::vector<Page> stack;                       // caminho ate a pasta atual
	std::map<std::string, std::vector<Item>> seen; // paginas ja lidas
	std::string server;                            // endereco em uso
	std::string index, indexLow, indexServer;      // allfiles.txt (UTF-8)
	std::string msg;
	uint16_t msgColor = GREEN;
	std::string typed;
	uint64_t typedAt = 0;
	uint64_t lastDraw = 0, started = 0;

	Page& P() { return stack.back(); }
	void Status(const std::string& m, uint16_t c = GREEN) { msg = m; msgColor = c; }
	void Line(const std::string& m, uint16_t c) { scr.FillRow(scr.Rows() - 2, BAR); scr.Text(1, scr.Rows() - 2, m, c, BAR); }
	void Draw();
	void Help();
	bool NeedNet();
	bool Wait(const std::string& what, uint64_t done, uint64_t total);
	bool Fetch(const std::string& url, const std::string& what, std::string& body, HttpReply& re);
	bool AskCert(const HttpReply& re);
	bool CheckPortal(const std::string& url);
	bool PortalAgain(const HttpReply& re);
	bool netChecked = false;                       // ja vimos se a rede pede login
	bool OpenDir(const std::string& url, bool reload = false);
	void Home(bool reload = false);
	void Refresh();
	void MarkHave(Page& p);
	void Enter();
	void Up();
	void ChangeServer();
	bool LoadIndex(bool reload);
	void Search(bool reload);
	void DownloadMarked();
	bool Download(Item& it, unsigned n, unsigned of);
	std::string LocalPath(const Item& it) { return std::string(MSXPI_DOWNLOAD "/") + localName(it.name); }
};

std::string titleOf(const std::string& url)
{
	return url_decode(url.substr(url.find("://") == std::string::npos ? 0 : url.find("://") + 3));
}

void Browser::Draw()
{
	unsigned rows = scr.Rows(), cols = scr.Cols();
	unsigned listRows = rows - 4;
	scr.FillRow(0, BLUE);
	scr.Text(0, 0, " Baixar da internet   (arquivos vao para " MSXPI_DOWNLOAD ")   F1 ajuda", WHITE, BLUE);
	scr.FillRow(1, SEL);
	if (stack.empty()) {
		scr.Text(1, 1, titleOf(server), YELLOW, SEL);
		for (unsigned r = 2; r < rows - 2; ++r) scr.FillRow(r, BLACK);
	} else {
		Page& p = P();
		std::u32string t = fromUtf8(p.title);
		std::string count = std::to_string(p.items.empty() ? 0 : p.cur + 1) + "/" + std::to_string(p.items.size());
		size_t room = cols - count.size() - 4;
		if (t.size() > room) t = U"..." + t.substr(t.size() - room + 3);
		scr.Text(1, 1, t, YELLOW, SEL);
		scr.Text(cols - unsigned(count.size()) - 1, 1, count, WHITE, SEL);
		if (p.cur >= p.items.size()) p.cur = p.items.empty() ? 0 : p.items.size() - 1;
		if (p.cur < p.top) p.top = p.cur;
		if (p.cur >= p.top + listRows) p.top = p.cur - listRows + 1;
		for (unsigned r = 0; r < listRows; ++r) {
			unsigned row = 2 + r;
			if (p.top + r >= p.items.size()) { scr.FillRow(row, BLACK); continue; }
			const Item& it = p.items[p.top + r];
			bool s = p.top + r == p.cur;
			uint16_t bg = s ? CYAN : BLACK;
			uint16_t fg = s ? BLACK : it.marked ? YELLOW : it.dir ? WHITE : it.have ? GREEN : GRAY;
			scr.FillRow(row, bg);
			if (it.marked) scr.Char(0, row, U'*', s ? RED : YELLOW, bg);
			std::u32string n = fromUtf8((it.dir ? "/" : "") + it.name);
			unsigned right = it.have ? 20 : 11;
			if (n.size() > cols - right - 1) n = n.substr(0, cols - right - 4) + U"...";
			scr.Text(1, row, n, fg, bg);
			if (it.have) scr.Text(cols - 19, row, std::string("baixado"), s ? BLACK : GREEN, bg);
			std::string sz = it.dir ? "<PASTA>" : it.size;
			scr.Text(cols - unsigned(sz.size()) - 1, row, sz, fg, bg);
		}
	}
	std::string m = msg;
	uint16_t c = msgColor;
	if (m.empty() && !typed.empty()) { m = "busca: " + typed; c = YELLOW; }
	if (m.empty() && !stack.empty() && !P().items.empty()) {
		Page& p = P();
		unsigned n = 0;
		for (auto& i : p.items) n += i.marked;
		if (n) { m = std::to_string(n) + (n == 1 ? " marcado" : " marcados") + ": F5 baixa"; c = YELLOW; }
		else if (p.url.empty()) { m = "em " + p.items[p.cur].where; c = GRAY; }
	}
	Line(m, c);
	scr.FillRow(rows - 1, BLACK);
	scr.Text(0, rows - 1, "Enter Abrir/Baixar  Espaco Marcar  F5 Baixar  F7 Buscar  F4 Ir a pasta  F2 Servidor  F8 Baixados  Esc Sair", CYAN, BLACK);
}

void Browser::Help()
{
	static const char* const lines[] = {
		"Baixar da internet",
		"",
		"  Enter / direita    abre a pasta ou baixa o arquivo",
		"  Backspace / esq.   pasta acima (ou sai dos resultados da busca)",
		"  letras             pula para o nome que comeca com elas",
		"  Espaco / Ins       marca varios arquivos;   F5 baixa os marcados, um por vez",
		"  F7                 busca no acervo inteiro (varias palavras: precisa ter todas)",
		"  F4                 nos resultados da busca: abre a pasta do arquivo",
		"  F6                 le de novo do servidor (na busca: atualiza o indice)",
		"  F8                 abre a pasta " MSXPI_DOWNLOAD " no gerenciador de arquivos",
		"  F2                 troca o endereco do servidor (vazio = volta ao File-Hunter)",
		"  Esc                cancela o download ou sai",
		"",
		"  Enter num arquivo ja baixado pergunta se vai para o MSX (ROM, disquete ou fita) ou se",
		"  baixa de novo. Os .zip sao usados direto, sem descompactar.",
		"",
		"  Outro servidor: serve qualquer endereco http ou https que mostre a lista de arquivos da",
		"  pasta (Apache, nginx, Abyss...). A busca so funciona se ele tiver um allfiles.txt.",
		"",
		"  O File-Hunter pede para nao sobrecarregar o servidor (quem abusa e bloqueado): por isso",
		"  os downloads sao um por vez e nao ha opcao de baixar pastas inteiras.",
		"",
		"Aperte qualquer tecla para voltar.",
	};
	scr.Clear(BLACK);
	unsigned r = 1;
	for (auto l : lines) { scr.Text(1, r, std::string(l), r == 1 ? YELLOW : WHITE, BLACK); ++r; }
	for (;;) { int sc = keys.Next(); if (sc >= 0) break; idle(); }
}

// garante a rede ligada e com IP; abre a tela de rede se preciso
bool Browser::NeedNet()
{
	if (!net_url().empty() && !net_wifi_is_off()) return true;
	if (!net_started()) {
		RunNetworkScreen(host->Config());
		keys.Reset();
		scr.Begin();
		if (!net_started()) { Status("A rede esta desligada: F6 tenta de novo.", RED); return false; }
	}
	uint64_t end = nowMs() + 30000;
	while (net_url().empty() && !net_wifi_is_off() && nowMs() < end) {
		if (nowMs() - lastDraw > 300) { lastDraw = nowMs(); Draw(); Line("Esperando a rede: " + net_status() + "   (Esc cancela)", YELLOW); }
		if (keys.Next() == K_ESC) break;
		idle();
	}
	if (!net_url().empty() && !net_wifi_is_off()) return true;
	Status("Sem rede: " + net_status() + "   (F12 > Rede)", RED);
	return false;
}

// progresso; false se o usuario apertou Esc
bool Browser::Wait(const std::string& what, uint64_t done, uint64_t total)
{
	uint64_t now = nowMs();
	int sc;
	while ((sc = keys.Next()) >= 0) if (sc == K_ESC) return false;
	if (now - lastDraw < 250) return true;
	lastDraw = now;
	std::string m = what;
	if (done) {
		uint64_t ms = std::max<uint64_t>(1, now - started);
		m += ": " + bytes(done);
		if (total) m += " de " + bytes(total) + " (" + std::to_string(unsigned(done * 100 / total)) + "%)";
		m += ", " + bytes(done * 1000 / ms) + "/s";
	} else if (!http_stage().empty()) m += " (" + http_stage() + ", " + std::to_string((now - started) / 1000) + " s)...";
	else m += "...";
	unsigned row = scr.Rows() - 2, cols = scr.Cols();
	Line(m, YELLOW);
	scr.FillRow(row + 1, BLACK);
	if (total) {
		unsigned w = cols - 14, full = unsigned(done * w / total);
		for (unsigned i = 0; i < w; ++i) scr.Char(i, row + 1, U' ', WHITE, i < full ? GREEN : DGRAY);
	}
	scr.Text(cols - 12, row + 1, std::string("Esc cancela"), CYAN, BLACK);
	return true;
}

// Redes com portal de acesso (hotel, visitantes...): faz o login antes do primeiro uso
bool Browser::CheckPortal(const std::string& url)
{
	Url u;
	if (netChecked || !u.Parse(url) || u.host.find_first_not_of("0123456789.") == std::string::npos) return true; // servidor local
	std::string why;
	if (PortalCheck(scr, keys, &why) == Portal::Refused) { Status("Erro: " + why, RED); return false; }
	netChecked = true;
	return true;
}

// Falhou no meio do uso: a sessao do portal pode ter vencido. true = repetir
bool Browser::PortalAgain(const HttpReply& re)
{
	if (re.cancelled || re.status || !netChecked) return false;
	netChecked = false;
	std::string why;
	return PortalCheck(scr, keys, &why) == Portal::LoggedIn;
}

bool Browser::AskCert(const HttpReply& re)
{
	if (!re.badCert) return false;
	if (Ask(scr, keys, "O certificado de " + re.certHost + " nao e reconhecido. Continuar assim mesmo? (S/N)", "sn") != 's') return false;
	http_trust_host(re.certHost);
	return true;
}

bool Browser::Fetch(const std::string& url, const std::string& what, std::string& body, HttpReply& re)
{
	if (!NeedNet()) { re.error = msg; return false; }
	if (!CheckPortal(url)) { re.error = msg.substr(6); return false; }
	for (;;) {
		started = nowMs();
		lastDraw = 0;
		bool ok = http_fetch(url, body, re, [&](uint64_t d, uint64_t t) { return Wait(what, d, t); });
		if (ok) return true;
		if (PortalAgain(re)) continue;
		if (!AskCert(re)) return false;
	}
}

void Browser::MarkHave(Page& p)
{
	std::set<std::string> have;
	DIR d;
	FILINFO fi;
	if (f_opendir(&d, MSXPI_DOWNLOAD) == FR_OK) {
		while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) have.insert(fold(fi.fname));
		f_closedir(&d);
	}
	for (auto& i : p.items) i.have = !i.dir && have.count(fold(localName(i.name)));
}

bool Browser::OpenDir(const std::string& url, bool reload)
{
	auto it = seen.find(url);
	if (it == seen.end() || reload) {
		Wait("Abrindo " + titleOf(url), 0, 0);
		std::string body;
		HttpReply re;
		if (!Fetch(url, "Abrindo " + titleOf(url), body, re)) {
			Status(re.cancelled ? "Cancelado." : "Erro: " + re.error + (stack.empty() ? "   F6 tenta de novo, F2 troca o servidor" : ""), re.cancelled ? YELLOW : RED);
			return false;
		}
		if (re.type.find("html") == std::string::npos) { Status("Este endereco nao e uma lista de arquivos (" + re.type + ").", RED); return false; }
		if (seen.size() > 60) seen.clear();
		it = seen.insert_or_assign(url, parseListing(body, re.url)).first;
	}
	Page p;
	p.url = url;
	p.title = titleOf(url);
	p.items = it->second;
	MarkHave(p);
	if (p.items.empty()) Status("Nenhum arquivo nesta pagina (a pasta esta vazia ou o servidor nao mostra a lista).", YELLOW);
	if (reload && !stack.empty() && P().url == url) { p.cur = P().cur; p.top = P().top; stack.back() = std::move(p); }
	else stack.push_back(std::move(p));
	return true;
}

void Browser::Home(bool reload)
{
	stack.clear();
	Draw();
	OpenDir(server, reload);
}

void Browser::Refresh()
{
	if (stack.empty()) { Home(true); return; }
	if (P().url.empty()) { Search(true); return; }
	if (OpenDir(P().url, true) && msg.empty()) Status("Lista atualizada.");
}

void Browser::Up()
{
	if (stack.size() > 1) { stack.pop_back(); MarkHave(P()); return; }
	if (stack.empty() || P().url.empty() || P().url == server) return;
	// chegou aqui pela busca (F4): sobe pelo endereco
	std::string from = P().url, up = url_resolve(from, "../");
	stack.clear();
	if (up.compare(0, server.size(), server) != 0) up = server;
	if (!OpenDir(up)) return;
	for (size_t i = 0; i < P().items.size(); ++i)
		if (url_decode(P().items[i].url) == url_decode(from)) P().cur = i;
}

void Browser::Enter()
{
	if (stack.empty() || P().items.empty()) return;
	Item& it = P().items[P().cur];
	if (it.dir) { OpenDir(it.url); return; }
	if (it.have) {
		std::string path = LocalPath(it), ext = extOf(it.name);
		char again = 0;
		bool ok = true;
		if (host->Running() && (ext == "zip" || ext == "gz" || ext == "rom" || ext == "dsk" || ext == "cas" || ext == "wav")) {
			std::string m = InsertZipAsk(scr, keys, host, path, "B baixar de novo", "b", &again, &ok);
			if (!again) { if (!m.empty()) Status(m, ok ? GREEN : RED); return; }
		} else if (Ask(scr, keys, "\"" + it.name.substr(0, 60) + "\" ja foi baixado. Baixar de novo? (S/N)", "sn") != 's') return;
	}
	if (Download(it, 1, 1)) Status("Baixado: " + it.name + (host->Running() ? "   (Enter usa no MSX)" : ""));
	MarkHave(P());
}

bool Browser::Download(Item& it, unsigned n, unsigned of)
{
	if (!NeedNet() || !CheckPortal(it.url)) return false;
	f_mkdir(MSXPI_DOWNLOAD);
	std::string path = LocalPath(it), tmp = MSXPI_DOWNLOAD "/MSXPI$$$.TMP";
	std::string what = "Baixando " + (of > 1 ? std::to_string(n) + "/" + std::to_string(of) + " " : std::string()) + it.name.substr(0, 48);
	HttpReply re;
	for (;;) {
		FIL f;
		FRESULT r = f_open(&f, tmp.c_str(), FA_WRITE | FA_CREATE_ALWAYS);
		if (r != FR_OK) { Status("Erro ao criar o arquivo em " MSXPI_DOWNLOAD " (FatFs " + std::to_string(int(r)) + ")", RED); return false; }
		std::vector<uint8_t> buf;
		buf.reserve(65536);
		std::string diskErr;
		auto flush = [&]() {
			UINT w = 0;
			if (buf.empty()) return true;
			bool ok = f_write(&f, buf.data(), UINT(buf.size()), &w) == FR_OK && w == buf.size();
			buf.clear();
			if (!ok) diskErr = "erro de gravacao (cartao cheio?)";
			return ok;
		};
		HttpRequest rq;
		rq.url = it.url;
		rq.poll = [&](uint64_t d, uint64_t t) { return Wait(what, d, t); };
		rq.begin = [&](uint64_t total) {
			DWORD fc = 0;
			FATFS* fs = nullptr;
			if (total && f_getfree("", &fc, &fs) == FR_OK && fs && uint64_t(fc) * fs->csize * 512u < total + (1u << 20)) {
				diskErr = "nao cabe no cartao (" + bytes(total) + ")";
				return false;
			}
			return true;
		};
		rq.sink = [&](const uint8_t* p, size_t k) {
			buf.insert(buf.end(), p, p + k);
			return buf.size() < 49152 || flush();
		};
		started = nowMs();
		lastDraw = 0;
		Wait(what, 0, 0);
		bool ok = http_get(rq, re) && flush();
		if (f_close(&f) != FR_OK && ok) { ok = false; diskErr = "erro de gravacao"; }
		if (ok) {
			f_unlink(path.c_str());
			r = f_rename(tmp.c_str(), path.c_str());
			if (r != FR_OK) { ok = false; diskErr = "nao foi possivel gravar com esse nome (FatFs " + std::to_string(int(r)) + ")"; }
		}
		if (!ok) f_unlink(tmp.c_str());
		sdcache_flush();
		if (ok) { it.have = true; it.marked = false; return true; }
		if (diskErr.empty() && (PortalAgain(re) || AskCert(re))) continue;
		if (re.cancelled) Status("Download cancelado.", YELLOW);
		else Status("Erro em " + it.name.substr(0, 40) + ": " + (diskErr.empty() ? re.error : diskErr), RED);
		return false;
	}
}

void Browser::DownloadMarked()
{
	if (stack.empty() || P().items.empty()) return;
	std::vector<size_t> q;
	for (size_t i = 0; i < P().items.size(); ++i) if (P().items[i].marked) q.push_back(i);
	if (q.empty()) {
		if (P().items[P().cur].dir) { Status("Entre na pasta e marque os arquivos (pastas inteiras nao sao baixadas).", YELLOW); return; }
		Enter();
		return;
	}
	unsigned done = 0;
	for (size_t k = 0; k < q.size(); ++k) {
		P().cur = q[k];
		Draw();
		if (!Download(P().items[q[k]], unsigned(k + 1), unsigned(q.size()))) break;
		++done;
		// folga entre os pedidos, para nao sobrecarregar o servidor
		uint64_t end = nowMs() + 1000;
		while (k + 1 < q.size() && nowMs() < end) idle();
	}
	MarkHave(P());
	if (done == q.size()) Status(std::to_string(done) + (done == 1 ? " arquivo baixado." : " arquivos baixados.") + "   F8 abre a pasta");
	else if (done) msg += "   (" + std::to_string(done) + " de " + std::to_string(q.size()) + " baixados)";
}

// ---------------------------------------------------------------- busca
bool Browser::LoadIndex(bool reload)
{
	if (!reload && !index.empty() && indexServer == server) return true;
	std::string mark = "# servidor: " + server + "\n";
	index.clear();
	if (!reload) {
		FIL f;
		if (f_open(&f, kIndexFile, FA_READ) == FR_OK) {
			UINT got = 0;
			std::string s(size_t(f_size(&f)), '\0');
			if (f_read(&f, s.data(), UINT(s.size()), &got) == FR_OK && got == s.size() && s.compare(0, mark.size(), mark) == 0)
				index = s.substr(mark.size());
			f_close(&f);
		}
	}
	if (index.empty()) {
		HttpReply re;
		if (!Fetch(url_resolve(server, "allfiles.txt"), "Baixando o indice do acervo (so na primeira busca)", index, re)) {
			index.clear();
			Status(re.cancelled ? "Cancelado." : re.status == 404 ? "Este servidor nao tem indice para busca (allfiles.txt): navegue pelas pastas."
			                                                     : "Erro no indice: " + re.error, re.cancelled ? YELLOW : RED);
			return false;
		}
		if (re.type.find("html") != std::string::npos) { index.clear(); Status("Este servidor nao tem indice para busca (allfiles.txt).", RED); return false; }
		f_mkdir(MSXPI_USER);
		FIL f;
		UINT a = 0, b = 0;
		if (f_open(&f, kIndexFile, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
			bool ok = f_write(&f, mark.data(), UINT(mark.size()), &a) == FR_OK && f_write(&f, index.data(), UINT(index.size()), &b) == FR_OK && b == index.size();
			f_close(&f);
			if (!ok) f_unlink(kIndexFile);
			sdcache_flush();
		}
	}
	indexServer = server;
	indexLow = fold(index); // mesmo tamanho em bytes
	return true;
}

void Browser::Search(bool reload)
{
	static std::u32string last;
	std::u32string v = last;
	if (!PromptLine(scr, keys, "Buscar no acervo (nome, ano, tipo...): ", v) || v.empty()) return;
	last = v;
	if (!LoadIndex(reload)) return;
	std::vector<std::string> words;
	std::string low = fold(toUtf8(v)), w;
	for (char c : low + " ") { if (c != ' ') w += c; else if (!w.empty()) { words.push_back(w); w.clear(); } }
	if (words.empty()) return;
	Page p;
	size_t total = 0, pos = index.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
	while (pos < index.size()) {
		size_t e = index.find('\n', pos);
		if (e == std::string::npos) e = index.size();
		size_t n = e - pos;
		if (n && index[e - 1] == '\r') --n;
		std::string_view line(indexLow.data() + pos, n);
		bool hit = n != 0;
		for (auto& x : words) if (hit && line.find(x) == std::string_view::npos) hit = false;
		if (hit && ++total <= kMaxResults) {
			std::string path = index.substr(pos, n);
			std::replace(path.begin(), path.end(), '\\', '/');
			size_t s = path.rfind('/');
			Item it;
			it.name = s == std::string::npos ? path : path.substr(s + 1);
			it.where = s == std::string::npos ? "/" : "/" + path.substr(0, s + 1);
			it.url = server + url_encode_path(path);
			p.items.push_back(std::move(it));
		}
		pos = e + 1;
	}
	if (p.items.empty()) { Status("Nada encontrado com \"" + toUtf8(v) + "\".", YELLOW); return; }
	p.title = "Busca: " + toUtf8(v) + "   (Backspace volta)";
	MarkHave(p);
	if (total > kMaxResults) Status(std::to_string(total) + " encontrados; mostrando " + std::to_string(kMaxResults) + ". Use mais palavras.", YELLOW);
	if (!stack.empty() && P().url.empty()) stack.pop_back();
	stack.push_back(std::move(p));
}

void Browser::ChangeServer()
{
	std::u32string v = fromUtf8(server);
	if (!PromptLine(scr, keys, "Servidor (vazio = File-Hunter): ", v)) return;
	std::string s = toUtf8(v);
	while (!s.empty() && s.front() == ' ') s.erase(0, 1);
	while (!s.empty() && s.back() == ' ') s.pop_back();
	if (s.empty()) s = MSXPI_DOWNLOAD_URL;
	if (s.find("://") == std::string::npos) s = "https://" + s;
	Url u;
	if (!u.Parse(s)) { Status("Endereco invalido. Exemplo: https://servidor.com/msx/", RED); return; }
	size_t q = u.path.find('?');
	if (q != std::string::npos) u.path.erase(q);
	if (u.path.back() != '/') u.path += '/';
	s = u.Str();
	if (s == server && !stack.empty()) return;
	std::string oldServer = server;
	auto oldStack = std::move(stack);
	server = s;
	Home(true);
	bool ok = !stack.empty() && !P().items.empty();
	if (!ok) {
		std::string why = msg;
		Draw();
		if (Ask(scr, keys, "Nao abriu uma lista neste endereco. Usar mesmo assim? (S/N)", "sn") != 's') {
			server = oldServer;
			stack = std::move(oldStack);
			Status(why, RED);
			return;
		}
	}
	host->Config().downloadURL = server;
	if (!IniSet(MSXPI_INI, {{"download_url", server}})) Status("Servidor trocado, mas nao foi possivel gravar no msxpi.ini.", RED);
	else if (ok) Status("Servidor trocado e gravado no msxpi.ini (download_url).");
	sdcache_flush();
}

void Browser::Run(MenuHost& h)
{
	host = &h;
	if (!scr.Begin()) return;
	keys.Reset();
	msg.clear();
	std::string want = h.Config().downloadURL;
	Url u;
	if (!u.Parse(want)) want = MSXPI_DOWNLOAD_URL;
	else { if (u.path.back() != '/') u.path += '/'; want = u.Str(); }
	if (want != server || stack.empty()) { server = want; Home(); }
	else MarkHave(P());
	bool dirty = true;
	for (;;) {
		if (dirty) { Draw(); dirty = false; }
		int sc = keys.Next();
		if (sc < 0) {
			if (!typed.empty() && nowMs() - typedAt > 1500) { typed.clear(); dirty = true; }
			idle();
			continue;
		}
		dirty = true;
		msg.clear();
		char32_t ch = keys.Char(sc);
		if (!ch && sc != K_BS) typed.clear();
		switch (sc) {
		case K_ESC: case K_F10: return;
		case K_F1: Help(); continue;
		case K_F2: ChangeServer(); continue;
		case 0x3E: DownloadMarked(); continue;  // F5
		case 0x3F: Refresh(); continue;         // F6
		case 0x40: Search(false); continue;     // F7
		case 0x41:                              // F8
			f_mkdir(MSXPI_DOWNLOAD);
			RunFileManager(MSXPI_DOWNLOAD, host);
			keys.Reset();
			scr.Begin();
			if (!stack.empty()) MarkHave(P());
			continue;
		case K_BS:
			if (!typed.empty()) { typed.pop_back(); continue; }
			Up();
			continue;
		case K_LEFT: Up(); continue;
		}
		if (stack.empty() || P().items.empty()) continue;
		Page& p = P();
		size_t last = p.items.size() - 1, page = scr.Rows() - 4;
		switch (sc) {
		case K_UP: if (p.cur) --p.cur; continue;
		case K_DOWN: if (p.cur < last) ++p.cur; continue;
		case K_PGUP: p.cur = p.cur > page ? p.cur - page : 0; continue;
		case K_PGDN: p.cur = std::min(last, p.cur + page); continue;
		case K_HOME: p.cur = 0; continue;
		case K_END: p.cur = last; continue;
		case K_RIGHT: case K_ENTER: case K_KPENTER: Enter(); continue;
		case 0x3D:                              // F4
			if (!p.url.empty()) { Status("F4 serve nos resultados da busca (F7).", YELLOW); continue; }
			{
				std::string target = p.items[p.cur].url, name = p.items[p.cur].name;
				auto old = std::move(stack);
				stack.clear();
				if (!OpenDir(url_resolve(target, "./"))) { stack = std::move(old); continue; }
				for (size_t i = 0; i < P().items.size(); ++i) if (P().items[i].name == name) P().cur = i;
			}
			continue;
		case K_INS:
			if (!p.items[p.cur].dir) p.items[p.cur].marked = !p.items[p.cur].marked;
			if (p.cur < last) ++p.cur;
			continue;
		}
		if (ch == U' ' && typed.empty()) {
			if (!p.items[p.cur].dir) p.items[p.cur].marked = !p.items[p.cur].marked;
			if (p.cur < last) ++p.cur;
			continue;
		}
		if (ch) {
			keys.dead = 0;
			uint64_t t = nowMs();
			if (t - typedAt > 1500) typed.clear();
			typedAt = t;
			typed += toUtf8(std::u32string(1, ch));
			std::string f = fold(typed);
			size_t from = typed.size() == 1 ? p.cur + 1 : p.cur;
			for (size_t k = 0; k < p.items.size(); ++k) {
				size_t i = (from + k) % p.items.size();
				if (fold(p.items[i].name).compare(0, f.size(), f) == 0) { p.cur = i; break; }
			}
		}
	}
}

// nome do primeiro arquivo do .zip (e o que o openMSX usa)
std::string zipFirst(const std::string& path)
{
	FIL f;
	uint8_t h[30 + 256];
	UINT n = 0;
	if (f_open(&f, path.c_str(), FA_READ) != FR_OK) return "";
	f_read(&f, h, sizeof h, &n);
	f_close(&f);
	if (n < 31 || memcmp(h, "PK\3\4", 4) != 0) return "";
	unsigned len = h[26] | (h[27] << 8);
	if (len > n - 30) len = n - 30;
	return toUtf8(fromOem(std::string(reinterpret_cast<char*>(h) + 30, len)));
}

Browser* g_Browser = nullptr;

} // namespace

std::string InsertZipAsk(Screen& scr, KeyIn& keys, MenuHost* host, const std::string& path,
                         const std::string& extra, const char* extraKeys, char* chosen, bool* ok)
{
	*ok = true;
	*chosen = 0;
	if (host && !host->Running()) host = nullptr;
	std::string name = toUtf8(fromOem(path.substr(path.rfind('/') + 1)));
	std::string in = host && extOf(path) == "zip" ? zipFirst(path) : name;
	std::u32string show = fromUtf8(in.empty() ? name : in.substr(in.rfind('/') + 1));
	if (show.size() > 24) show = show.substr(0, 17) + U".." + show.substr(show.size() - 5);
	std::string acc = std::string(host ? "rdf" : "") + extraKeys;
	char c = Ask(scr, keys, "\"" + toUtf8(show) + "\": " + extra + (host ? "  No MSX: R ROM  D disquete  F fita" : "") + "  (Esc)", acc.c_str());
	if (!c) return "";
	if (strchr(extraKeys, c)) { *chosen = c; return ""; }
	std::string cmd = c == 'r' ? "carta" : c == 'd' ? "diska" : "cassetteplayer insert";
	std::string err = host->Execute(cmd + " " + TclQuote(toUtf8(fromOem(path))));
	if (!err.empty()) { *ok = false; return "Erro: " + err; }
	if (c == 'r' && Ask(scr, keys, "Reiniciar o MSX para a ROM rodar? (S/N)", "sn") == 's') {
		host->Execute("reset");
		return "ROM no slot A e MSX reiniciado.";
	}
	return std::string("Colocado ") + (c == 'r' ? "no slot A" : c == 'd' ? "no drive A" : "no gravador") + ": " + toUtf8(show);
}

void RunDownloadBrowser(MenuHost& host)
{
	if (!g_Browser) g_Browser = new Browser; // lembra a pasta entre aberturas
	g_Browser->Run(host);
}
