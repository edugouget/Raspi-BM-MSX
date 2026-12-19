// MSXPi - console Tcl (ver console.h). Tela de texto em tela cheia (fonte 8x16
// Latin-1), teclado com repeticao e acentos do ABNT2, historico gravado em
// /msxpi/user/console_history e completacao com Tab como no bash.
#include "console.h"
#include "sdcache.h"
#include "acervo.h"
#include "editor.h"
#include "config.h"
#include "input.h"
#include "kernel.h"
#include "textscreen.h"

#include <fatfs/ff.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

using namespace txt;

namespace {

constexpr uint16_t FG = 0xC618, CMD = 0xFFE0, ERR = 0xF9E7, PROMPT = 0x07E0, TITLE_BG = 0x18E3, HINT = 0x07FF;
constexpr const char* kHistFile = MSXPI_ROOT "/user/console_history";
constexpr size_t kHistMax = 1000;

// comandos do proprio console (nao sao do openMSX)
const char* const kBuiltins[] = {"acervo", "arquivos", "clear", "cls", "edit", "exit", "history", "mc", "quit", "sdcache", "sdstats"};

struct Line { std::u32string text; uint16_t color; };

class Console
{
public:
	void Run(MenuHost& h);

private:
	void Print(const std::string& utf8, uint16_t color);
	void PrintColumns(std::vector<std::string> items);
	void Execute();
	bool ExpandHistory(std::string& cmd);
	void Key(int sc);
	void Complete();
	void CompleteFile(size_t tokStart);
	void SearchKey(int sc);
	void Draw();
	void LoadHistory();
	void AddHistory(const std::string& cmd);

	MenuHost* host = nullptr;
	Screen scr;
	KeyIn keys;
	std::deque<Line> lines;
	std::vector<std::string> history;
	bool histLoaded = false;
	int histPos = -1;
	std::u32string saved;   // linha sendo digitada antes de navegar no historico
	std::u32string input;
	size_t cursor = 0;
	std::u32string killed;  // Ctrl+K/U/W (Ctrl+Y cola)
	int scroll = 0;         // linhas acima do fim
	bool quit = false, dirty = true;
	bool lastTab = false;   // Tab anterior nao completou nada: o proximo lista as opcoes
	// Ctrl+R (busca reversa no historico)
	bool searching = false;
	std::u32string search;
	int searchPos = -1;
};

// ---------------------------------------------------------------- historico
void Console::LoadHistory()
{
	if (histLoaded) return;
	histLoaded = true;
	FILE* f = fopen(kHistFile, "r");
	if (!f) return;
	char buf[1024];
	while (fgets(buf, sizeof buf, f)) {
		std::string l = buf;
		while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
		if (!l.empty()) history.push_back(l);
	}
	fclose(f);
	if (history.size() > kHistMax * 2) { // arquivo cresceu demais: regrava so o fim
		history.erase(history.begin(), history.end() - long(kHistMax));
		if (FILE* w = fopen(kHistFile, "w")) {
			for (auto& l : history) fprintf(w, "%s\n", l.c_str());
			fclose(w);
			sdcache_flush();
		}
	}
	if (history.size() > kHistMax) history.erase(history.begin(), history.end() - long(kHistMax));
}

void Console::AddHistory(const std::string& cmd)
{
	if (cmd.empty() || cmd[0] == ' ') return;          // como HISTCONTROL=ignorespace
	if (!history.empty() && history.back() == cmd) return; // e ignoredups
	history.push_back(cmd);
	if (history.size() > kHistMax) history.erase(history.begin());
	f_mkdir(MSXPI_ROOT "/user");
	if (FILE* f = fopen(kHistFile, "a")) {
		fprintf(f, "%s\n", cmd.c_str());
		fclose(f);
		sdcache_flush();
	}
}

// !! (ultimo), !n (numero), !-n, !prefixo
bool Console::ExpandHistory(std::string& cmd)
{
	if (cmd.size() < 2 || cmd[0] != '!') return true;
	std::string arg = cmd.substr(1), found;
	if (arg == "!") { if (!history.empty()) found = history.back(); }
	else if (isdigit((unsigned char)arg[0]) || (arg[0] == '-' && arg.size() > 1)) {
		int n = atoi(arg.c_str());
		int idx = n > 0 ? n - 1 : int(history.size()) + n;
		if (idx >= 0 && idx < int(history.size())) found = history[size_t(idx)];
	} else {
		for (auto it = history.rbegin(); it != history.rend(); ++it)
			if (it->compare(0, arg.size(), arg) == 0) { found = *it; break; }
	}
	if (found.empty()) { Print("!" + arg + ": evento nao encontrado no historico", ERR); return false; }
	cmd = found;
	Print(cmd, FG);
	return true;
}

// ---------------------------------------------------------------- saida
void Console::Print(const std::string& s, uint16_t color)
{
	unsigned cols = scr.Cols() ? scr.Cols() : 80;
	std::u32string u = fromUtf8(s);
	size_t start = 0;
	while (start <= u.size()) {
		size_t nl = u.find(U'\n', start);
		std::u32string part = u.substr(start, nl == std::u32string::npos ? std::u32string::npos : nl - start);
		for (auto& c : part) if (c == U'\t') c = U' ';
		do {
			lines.push_back({part.substr(0, cols), color});
			part = part.size() > cols ? part.substr(cols) : std::u32string();
		} while (!part.empty());
		if (nl == std::u32string::npos) break;
		start = nl + 1;
	}
	while (lines.size() > 2000) lines.pop_front();
	scroll = 0;
	dirty = true;
}

void Console::PrintColumns(std::vector<std::string> items)
{
	std::sort(items.begin(), items.end());
	items.erase(std::unique(items.begin(), items.end()), items.end());
	size_t w = 0;
	for (auto& i : items) w = std::max(w, fromUtf8(i).size());
	w += 2;
	size_t per = std::max<size_t>(1, scr.Cols() / w);
	size_t nrows = (items.size() + per - 1) / per;
	for (size_t r = 0; r < nrows; ++r) { // em colunas, de cima para baixo, como o bash
		std::string l;
		for (size_t c = 0; c < per; ++c) {
			size_t i = c * nrows + r;
			if (i >= items.size()) break;
			l += items[i];
			if (c + 1 < per) l += std::string(w - fromUtf8(items[i]).size(), ' ');
		}
		Print(l, HINT);
	}
}

// ---------------------------------------------------------------- comandos
void Console::Execute()
{
	std::string cmd = toUtf8(input);
	Print("% " + cmd, CMD);
	input.clear();
	cursor = 0;
	histPos = -1;
	if (cmd.find_first_not_of(' ') == std::string::npos) return;
	if (!ExpandHistory(cmd)) return;
	AddHistory(cmd);
	std::string word = cmd.substr(0, cmd.find(' '));
	if (cmd == "clear" || cmd == "cls") { lines.clear(); dirty = true; return; }
	if (cmd == "exit" || cmd == "quit") { quit = true; return; } // nao desliga o emulador
	if (word == "history") {
		size_t n = history.size(), from = 0;
		std::string a = cmd.size() > 8 ? cmd.substr(8) : "";
		if (a == "-c") {
			history.clear();
			f_unlink(kHistFile);
			sdcache_flush();
			Print("historico apagado", FG);
			return;
		}
		if (!a.empty() && atoi(a.c_str()) > 0) from = n > size_t(atoi(a.c_str())) ? n - size_t(atoi(a.c_str())) : 0;
		else from = n > 50 ? n - 50 : 0;
		char num[16];
		for (size_t i = from; i < n; ++i) { snprintf(num, sizeof num, "%5u  ", unsigned(i + 1)); Print(num + history[i], FG); }
		return;
	}
	if (cmd == "sdstats" || cmd == "sdstats reset") {
		char buf[600];
		sdcache_stats(buf, sizeof buf, cmd != "sdstats");
		Print(buf, FG);
		return;
	}
	if (cmd == "sdcache on" || cmd == "sdcache off") {
		sdcache_enable(cmd == "sdcache on");
		Print(sdcache_enabled() ? "cache do cartao ligado" : "cache do cartao desligado", FG);
		return;
	}
	if (word == "mc" || word == "arquivos") { RunFileManager(MSXPI_ROOT, host); keys.Reset(); scr.Begin(); dirty = true; return; }
	if (word == "acervo") { RunDownloadBrowser(*host); keys.Reset(); scr.Begin(); dirty = true; return; }
	if (word == "edit") { // editor de texto / gerenciador de arquivos local
		std::string f = cmd.size() > 5 ? cmd.substr(5) : "";
		while (!f.empty() && f.front() == ' ') f.erase(0, 1);
		while (!f.empty() && f.back() == ' ') f.pop_back();
		std::string path = f.empty() ? "" : f[0] == '/' ? f : std::string(MSXPI_ROOT "/") + f;
		FILINFO fi;
		if (f.empty()) RunFileManager(MSXPI_ROOT, host);
		else if (f_stat(toOem(fromUtf8(path)).c_str(), &fi) == FR_OK && (fi.fattrib & AM_DIR)) RunFileManager(toOem(fromUtf8(path)), host);
		else RunTextEditor(toOem(fromUtf8(path)));
		keys.Reset();
		scr.Begin();
		dirty = true;
		return;
	}
	std::string result;
	std::string err = host->Execute(cmd, &result);
	if (!err.empty()) Print(err, ERR);
	else if (!result.empty()) Print(result, FG);
}

// ---------------------------------------------------------------- Tab
// Nomes de arquivo do cartao (para "edit"), relativos a /msxpi
void Console::CompleteFile(size_t tokStart)
{
	std::u32string tok = input.substr(tokStart, cursor - tokStart);
	std::string t = toOem(tok);
	size_t slash = t.rfind('/');
	std::string dirPart = slash == std::string::npos ? "" : t.substr(0, slash + 1);
	std::string base = slash == std::string::npos ? t : t.substr(slash + 1);
	std::string dir = dirPart.empty() ? MSXPI_ROOT : dirPart[0] == '/' ? dirPart : std::string(MSXPI_ROOT "/") + dirPart;
	if (dir.size() > 1 && dir.back() == '/') dir.pop_back();
	std::vector<std::string> names;
	DIR d;
	FILINFO fi;
	if (f_opendir(&d, dir.c_str()) == FR_OK) {
		while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
			std::string n = fi.fname;
			if (strncasecmp(n.c_str(), base.c_str(), base.size()) != 0) continue;
			names.push_back(n + ((fi.fattrib & AM_DIR) ? "/" : ""));
		}
		f_closedir(&d);
	}
	if (names.empty()) return;
	std::string common = names[0];
	for (auto& n : names) {
		size_t i = 0;
		while (i < common.size() && i < n.size() && tolower((unsigned char)common[i]) == tolower((unsigned char)n[i])) ++i;
		common.resize(i);
	}
	if (names.size() == 1 && common.back() != '/') common += ' ';
	if (common.size() > base.size() || (names.size() == 1 && common != base)) {
		std::u32string rep = fromOem(dirPart + common);
		input.replace(tokStart, cursor - tokStart, rep);
		cursor = tokStart + rep.size();
		lastTab = false;
		return;
	}
	if (lastTab) {
		Print("% " + toUtf8(input), CMD);
		std::vector<std::string> shown;
		for (auto& n : names) shown.push_back(toUtf8(fromOem(n)));
		PrintColumns(shown);
		lastTab = false;
	} else lastTab = true;
}

void Console::Complete()
{
	std::u32string before = input.substr(0, cursor);
	// palavra atual
	size_t tokStart = before.find_last_of(U" \t[{;\"");
	tokStart = tokStart == std::u32string::npos ? 0 : tokStart + 1;
	size_t k = tokStart;
	while (k > 0 && input[k - 1] == U' ') --k;
	bool firstWord = k == 0 || input[k - 1] == U'[' || input[k - 1] == U';';
	size_t firstStart = input.find_first_not_of(U' ');
	std::string first = firstStart == std::u32string::npos ? "" : toUtf8(input.substr(firstStart));
	first = first.substr(0, first.find(' '));

	if (!firstWord && first == "edit") { CompleteFile(tokStart); return; }

	std::vector<std::string> cands;
	if (firstWord) {
		// nomes de comandos: do openMSX/Tcl e do console
		std::string prefix = toUtf8(before.substr(tokStart));
		std::string list;
		host->Execute("lsort [info commands " + TclQuote(prefix) + "*]", &list);
		std::u32string ul = fromUtf8(list);
		size_t p = 0;
		std::string l = toUtf8(ul);
		while (p < l.size()) {
			size_t e = l.find(' ', p);
			std::string w = l.substr(p, e == std::string::npos ? std::string::npos : e - p);
			if (!w.empty() && w[0] != '_' && (w.find("::") == std::string::npos || prefix.find("::") != std::string::npos)) cands.push_back(w);
			if (e == std::string::npos) break;
			p = e + 1;
		}
		for (auto b : kBuiltins) if (strncmp(b, prefix.c_str(), prefix.size()) == 0) cands.push_back(b);
		std::sort(cands.begin(), cands.end());
		cands.erase(std::unique(cands.begin(), cands.end()), cands.end());
		if (cands.empty()) { lastTab = false; return; }
		std::string common = cands[0];
		for (auto& c : cands) {
			size_t i = 0;
			while (i < common.size() && i < c.size() && common[i] == c[i]) ++i;
			common.resize(i);
		}
		if (cands.size() == 1) common += ' ';
		if (common.size() > prefix.size()) {
			std::u32string rep = fromUtf8(common);
			input.replace(tokStart, cursor - tokStart, rep);
			cursor = tokStart + rep.size();
			lastTab = false;
			return;
		}
	} else {
		// argumentos: completacao do proprio openMSX (settings, maquinas, arquivos...)
		std::string line = toUtf8(before);
		std::string r = host->Complete(line, &cands);
		if (r != line) {
			std::u32string rep = fromUtf8(r);
			input = rep + input.substr(cursor);
			cursor = rep.size();
			lastTab = false;
			return;
		}
		if (cands.empty()) { lastTab = false; return; }
	}
	// nada a completar: o segundo Tab lista as opcoes (como no bash)
	if (!lastTab) { lastTab = true; return; }
	lastTab = false;
	Print("% " + toUtf8(input), CMD);
	if (cands.size() > 200) {
		Print("(" + std::to_string(cands.size()) + " opcoes; digite mais letras)", HINT);
		return;
	}
	PrintColumns(cands);
}

// ---------------------------------------------------------------- teclado
void Console::SearchKey(int sc)
{
	auto find = [&](int from) {
		std::string s = toUtf8(search);
		for (int i = from; i >= 0; --i)
			if (history[size_t(i)].find(s) != std::string::npos) { searchPos = i; return true; }
		return false;
	};
	if (keys.ctrl && sc == letter('r')) { // proxima ocorrencia mais antiga
		if (searchPos > 0) find(searchPos - 1);
		return;
	}
	if (sc == K_ESC || (keys.ctrl && (sc == letter('g') || sc == letter('c')))) { searching = false; return; }
	if (sc == K_BS) {
		if (!search.empty()) search.pop_back();
		find(int(history.size()) - 1);
		return;
	}
	if (sc == K_ENTER || sc == K_KPENTER || sc == K_LEFT || sc == K_RIGHT || sc == K_HOME || sc == K_END || sc == K_UP || sc == K_DOWN) {
		searching = false;
		if (searchPos >= 0) { input = fromUtf8(history[size_t(searchPos)]); cursor = input.size(); }
		if (sc == K_ENTER || sc == K_KPENTER) Execute();
		return;
	}
	std::u32string t = keys.Text(sc);
	if (t.empty()) return;
	search += t;
	if (!find(searchPos >= 0 ? searchPos : int(history.size()) - 1)) find(int(history.size()) - 1);
}

void Console::Key(int sc)
{
	dirty = true;
	if (searching) { SearchKey(sc); return; }
	if (sc != K_TAB) lastTab = false;
	auto isWord = [](char32_t c) { return c != U' ' && c != U'[' && c != U']' && c != U'{' && c != U'}' && c != U'"' && c != U';'; };
	if (keys.ctrl) {
		switch (sc) {
		case letter('a'): cursor = 0; return;
		case letter('e'): cursor = input.size(); return;
		case letter('b'): if (cursor) --cursor; return;
		case letter('f'): if (cursor < input.size()) ++cursor; return;
		case letter('k'): killed = input.substr(cursor); input.erase(cursor); return;
		case letter('u'): killed = input.substr(0, cursor); input.erase(0, cursor); cursor = 0; return;
		case letter('w'): {
			size_t x = cursor;
			while (x > 0 && input[x - 1] == U' ') --x;
			while (x > 0 && isWord(input[x - 1])) --x;
			killed = input.substr(x, cursor - x);
			input.erase(x, cursor - x);
			cursor = x;
			return;
		}
		case letter('y'): input.insert(cursor, killed); cursor += killed.size(); return;
		case letter('l'): lines.clear(); return;
		case letter('c'): Print("% " + toUtf8(input) + "^C", CMD); input.clear(); cursor = 0; histPos = -1; return;
		case letter('d'):
			if (input.empty()) quit = true;
			else if (cursor < input.size()) input.erase(cursor, 1);
			return;
		case letter('r'):
			if (history.empty()) return;
			searching = true; search.clear(); searchPos = int(history.size()) - 1;
			return;
		case letter('p'): sc = K_UP; break;
		case letter('n'): sc = K_DOWN; break;
		case K_LEFT:
			while (cursor > 0 && !isWord(input[cursor - 1])) --cursor;
			while (cursor > 0 && isWord(input[cursor - 1])) --cursor;
			return;
		case K_RIGHT:
			while (cursor < input.size() && !isWord(input[cursor])) ++cursor;
			while (cursor < input.size() && isWord(input[cursor])) ++cursor;
			return;
		case K_HOME: scroll = int(lines.size()); return;
		case K_END: scroll = 0; return;
		default:
			if (sc != K_UP && sc != K_DOWN) return;
		}
	}
	switch (sc) {
	case K_ESC: case K_F10: quit = true; return;
	case K_ENTER: case K_KPENTER: Execute(); return;
	case K_TAB: Complete(); return;
	case K_BS: if (cursor) input.erase(--cursor, 1); return;
	case K_DEL: if (cursor < input.size()) input.erase(cursor, 1); return;
	case K_LEFT: if (cursor) --cursor; return;
	case K_RIGHT: if (cursor < input.size()) ++cursor; return;
	case K_HOME: cursor = 0; return;
	case K_END: cursor = input.size(); return;
	case K_PGUP: scroll += int(scr.Rows()) - 3; return;
	case K_PGDN: scroll -= int(scr.Rows()) - 3; if (scroll < 0) scroll = 0; return;
	case K_UP:
		if (history.empty()) return;
		if (histPos < 0) { saved = input; histPos = int(history.size()) - 1; }
		else if (histPos > 0) --histPos;
		else return;
		input = fromUtf8(history[size_t(histPos)]);
		cursor = input.size();
		return;
	case K_DOWN:
		if (histPos < 0) return;
		if (++histPos >= int(history.size())) { histPos = -1; input = saved; }
		else input = fromUtf8(history[size_t(histPos)]);
		cursor = input.size();
		return;
	}
	std::u32string t = keys.Text(sc);
	if (!t.empty()) {
		input.insert(cursor, t);
		cursor += t.size();
	}
}

void Console::Draw()
{
	unsigned cols = scr.Cols(), rows = scr.Rows();
	scr.Clear(BLACK);
	scr.FillRow(0, TITLE_BG);
	scr.Text(0, 0, " Console Tcl  -  Esc sai  Tab completa  setas/^R historico  PgUp/PgDn rola  history", WHITE, TITLE_BG);

	unsigned outRows = rows - 2;
	int maxScroll = int(lines.size()) > int(outRows) ? int(lines.size()) - int(outRows) : 0;
	if (scroll > maxScroll) scroll = maxScroll;
	int first = int(lines.size()) - int(outRows) - scroll;
	if (first < 0) first = 0;
	for (unsigned r = 0; r < outRows && first + int(r) < int(lines.size()); ++r) {
		const Line& l = lines[size_t(first) + r];
		scr.Text(0, 1 + r, l.text, l.color, BLACK);
	}
	if (scroll) scr.Text(cols - 10, rows - 2, " [rolado] ", BLACK, CMD);

	std::u32string prompt = U"% ";
	std::u32string shown = input;
	size_t cur = cursor;
	if (searching) {
		prompt = U"(busca no historico)'" + search + U"': ";
		shown = searchPos >= 0 ? fromUtf8(history[size_t(searchPos)]) : U"";
		size_t at = shown.find(search);
		cur = at == std::u32string::npos ? shown.size() : at;
	}
	unsigned pw = unsigned(prompt.size());
	if (pw > cols / 2) { prompt = prompt.substr(prompt.size() - cols / 2); pw = unsigned(prompt.size()); }
	unsigned avail = cols - pw - 1;
	size_t off = cur > avail ? cur - avail : 0;
	scr.Text(0, rows - 1, prompt, searching ? HINT : PROMPT, BLACK);
	scr.Text(pw, rows - 1, shown.substr(off, avail), CMD, BLACK);
	unsigned cc = pw + unsigned(cur - off);
	scr.Char(cc, rows - 1, cur < shown.size() ? shown[cur] : U' ', BLACK, WHITE);
	dirty = false;
}

void Console::Run(MenuHost& h)
{
	host = &h;
	quit = false;
	dirty = true;
	searching = false;
	if (!scr.Begin()) return;
	keys.Reset();
	LoadHistory();
	if (lines.empty()) {
		Print("Comandos do openMSX e Tcl (set, expr, proc...). Exemplos:", FG);
		Print("  help | set throttle off | savestate meujogo | loadstate meujogo", FG);
		Print("  reset | diska /msxpi/disks/jogo.dsk | machine_info | clear", FG);
		Print("  cpuregs | slotmap | vdpregs | get_screen | peek 0xfc4a | about disk", FG);
		Print("  edit msxpi.ini (editor de texto) | mc (arquivos) | acervo (baixar da internet) | sdstats | history", FG);
		Print("Tab completa comandos, settings e arquivos (2x Tab lista as opcoes).", FG);
		Print("Historico: setas, Ctrl+R busca, !! repete, !n roda o comando n.", FG);
		Print("Estados ficam em " MSXPI_SAVESTATES " (nome.oms).", FG);
	}
	msxpi_input_flush();
	while (!quit) {
		int sc = keys.Next();
		if (sc >= 0) { Key(sc); continue; } // processa toda a fila antes de redesenhar
		if (dirty) Draw();
		idle();
	}
	msxpi_input_flush();
}

} // namespace

void RunConsole(MenuHost& host)
{
	static Console* console = new Console; // mantem saida e historico entre aberturas
	console->Run(host);
}
