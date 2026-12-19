// MSXPi - editor de texto local (ver editor.h). Desenha com txt::Screen e le o
// teclado USB direto da fila de entrada (o MSX fica parado enquanto isso).
#include "editor.h"
#include "dskimage.h"
#include "config.h"
#include "input.h"
#include "kernel.h"
#include "sdcache.h"
#include "textscreen.h"

#include <fatfs/ff.h>

#include <algorithm>
#include <cstring>
#include <vector>

using namespace txt;
constexpr uint16_t COMMENT = 0x8410;

namespace {

std::string lower(std::string s)
{
	for (auto& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32);
	return s;
}

std::string extOf(const std::string& name)
{
	size_t dot = name.rfind('.');
	size_t slash = name.rfind('/');
	if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
	return lower(name.substr(dot + 1));
}

bool isTextExt(const std::string& e)
{
	static const char* const exts[] = {"xml", "ini", "txt", "md", "tcl", "cfg", "conf", "json",
	                                   "bat", "log", "csv", "html", "htm", "css", "js", "sh", nullptr};
	for (auto p = exts; *p; ++p) if (e == *p) return true;
	return false;
}

std::string fmtSize(FSIZE_t n)
{
	char b[32];
	if (n < 10000) snprintf(b, sizeof b, "%u B", unsigned(n));
	else if (n < 10000ull * 1024) snprintf(b, sizeof b, "%u KB", unsigned((n + 1023) / 1024));
	else snprintf(b, sizeof b, "%u MB", unsigned((n + (1 << 20) - 1) >> 20));
	return b;
}

// ---------------------------------------------------------------- editor
enum class Lang { Plain, Ini, Xml, Md };

constexpr unsigned TABW = 4;
constexpr size_t MAX_FILE = 2u << 20;

struct Snap { std::vector<std::u32string> lines; size_t cy, cx; };

class Editor
{
public:
	bool Load(const std::string& p, std::string& err);
	bool Run();

private:
	// edicao
	size_t vcol(size_t y, size_t x) const;
	size_t idxAt(size_t y, size_t v) const;
	void Checkpoint(int kind);
	void Undo();
	void Redo();
	void Modified() { modified = true; }
	bool SelRange(size_t& y1, size_t& x1, size_t& y2, size_t& x2) const;
	std::u32string SelText() const;
	bool DelSel();
	void Insert(const std::u32string& t);
	void Backspace();
	void DeleteFwd();
	void Move(int sc);
	bool Find(bool fromNext);
	void GotoLine();
	bool Save();
	bool ConfirmExit();
	void Key(int sc);
	void Copy(bool cut);
	void Paste();
	void Help();

	// desenho
	void Draw();
	void Colorize(size_t y, const std::u32string& s, std::vector<uint16_t>& col, int& state) const;
	int StateBefore(size_t y) const;
	void SetMsg(const std::string& m, uint16_t c = GREEN) { msg = m; msgColor = c; }

	std::string path;
	std::vector<std::u32string> L{U""};
	bool crlf = false, utf8 = true, modified = false, saved = false, quit = false, isNew = false;
	bool msxText = false;       // arquivo dentro de uma imagem .dsk
	std::string ctrlZ;          // Ctrl+Z no fim do arquivo do MSX
	size_t cy = 0, cx = 0, top = 0, left = 0, want = 0;
	bool sel = false;
	bool mark = false;     // F4: marcar com as setas sem segurar Shift
	size_t ay = 0, ax = 0;
	std::vector<Snap> undo, redo;
	int lastKind = 0;
	size_t maxUndo = 100;
	std::u32string findText;
	std::u32string indentUnit = U"  ";
	std::string msg;
	uint16_t msgColor = GREEN;
	Lang lang = Lang::Plain;
	Screen scr;
	KeyIn keys;
	unsigned textRows = 1, textCols = 1, gutter = 6;
};

std::u32string g_Clip; // area de transferencia (compartilhada entre arquivos)
bool g_ClipLine = false; // copiada como linha inteira (cola acima da linha atual)

bool Editor::Load(const std::string& p, std::string& err)
{
	path = p;
	std::string e = extOf(p);
	lang = e == "xml" || e == "html" || e == "htm" ? Lang::Xml
	     : e == "md" ? Lang::Md
	     : e == "txt" || e == "log" || e == "csv" ? Lang::Plain : Lang::Ini;
	FIL f;
	FRESULT r = f_open(&f, p.c_str(), FA_READ);
	msxText = dsk_index(p) >= 0;
	if (r == FR_NO_FILE) { isNew = true; if (msxText) { crlf = true; utf8 = false; } return true; }
	if (r != FR_OK) { err = "nao foi possivel abrir (erro " + std::to_string(int(r)) + ")"; return false; }
	FSIZE_t size = f_size(&f);
	if (size > MAX_FILE) { f_close(&f); err = "arquivo grande demais para o editor (" + fmtSize(size) + ")"; return false; }
	std::string data(size_t(size), '\0');
	UINT got = 0;
	r = f_read(&f, data.data(), UINT(size), &got);
	f_close(&f);
	if (r != FR_OK || got != size) { err = "erro de leitura"; return false; }
	if (data.find('\0') != std::string::npos) { err = "arquivo binario (nao e texto)"; return false; }
	if (data.size() >= 3 && data.compare(0, 3, "\xEF\xBB\xBF") == 0) data.erase(0, 3); // BOM
	std::u32string all;
	if (msxText) { // arquivo do MSX: um byte por caractere, e Ctrl+Z marca o fim
		utf8 = false;
		size_t z = data.size();
		while (z && data[z - 1] == 0x1A) --z;
		ctrlZ = data.substr(z);
		data.resize(z);
		for (char c : data) all += char32_t((unsigned char)c);
	} else all = fromUtf8(data, &utf8);
	size_t nCR = 0, nLF = 0;
	for (size_t i = 0; i < all.size(); ++i) if (all[i] == U'\n') { ++nLF; if (i && all[i - 1] == U'\r') ++nCR; }
	crlf = nLF ? nCR * 2 >= nLF : msxText;
	L.clear();
	size_t start = 0;
	for (;;) {
		size_t nl = all.find(U'\n', start);
		std::u32string line = all.substr(start, nl == std::u32string::npos ? std::u32string::npos : nl - start);
		if (!line.empty() && line.back() == U'\r') line.pop_back();
		L.push_back(std::move(line));
		if (nl == std::u32string::npos) break;
		start = nl + 1;
	}
	// indentacao usada no arquivo
	for (auto& l : L) {
		if (!l.empty() && l[0] == U'\t') { indentUnit = U"\t"; break; }
		if (l.size() > 4 && l.compare(0, 4, U"    ") == 0 && lang != Lang::Xml) indentUnit = U"    ";
	}
	if (size > 256 * 1024) maxUndo = 20;
	return true;
}

size_t Editor::vcol(size_t y, size_t x) const
{
	const auto& s = L[y];
	size_t v = 0;
	for (size_t i = 0; i < x && i < s.size(); ++i) v = s[i] == U'\t' ? (v / TABW + 1) * TABW : v + 1;
	return v;
}

size_t Editor::idxAt(size_t y, size_t v) const
{
	const auto& s = L[y];
	size_t c = 0;
	for (size_t i = 0; i < s.size(); ++i) {
		size_t n = s[i] == U'\t' ? (c / TABW + 1) * TABW : c + 1;
		if (n > v) return i;
		c = n;
	}
	return s.size();
}

void Editor::Checkpoint(int kind)
{
	if (kind != 0 && kind == lastKind) return;
	undo.push_back({L, cy, cx});
	if (undo.size() > maxUndo) undo.erase(undo.begin());
	redo.clear();
	lastKind = kind;
}

void Editor::Undo()
{
	if (undo.empty()) { SetMsg("nada para desfazer", YELLOW); return; }
	redo.push_back({L, cy, cx});
	L = std::move(undo.back().lines); cy = undo.back().cy; cx = undo.back().cx;
	undo.pop_back();
	sel = false; lastKind = 0; modified = true;
}

void Editor::Redo()
{
	if (redo.empty()) { SetMsg("nada para refazer", YELLOW); return; }
	undo.push_back({L, cy, cx});
	L = std::move(redo.back().lines); cy = redo.back().cy; cx = redo.back().cx;
	redo.pop_back();
	sel = false; lastKind = 0; modified = true;
}

bool Editor::SelRange(size_t& y1, size_t& x1, size_t& y2, size_t& x2) const
{
	if (!sel || (ay == cy && ax == cx)) return false;
	if (ay < cy || (ay == cy && ax < cx)) { y1 = ay; x1 = ax; y2 = cy; x2 = cx; }
	else { y1 = cy; x1 = cx; y2 = ay; x2 = ax; }
	return true;
}

std::u32string Editor::SelText() const
{
	size_t y1, x1, y2, x2;
	if (!SelRange(y1, x1, y2, x2)) return U"";
	if (y1 == y2) return L[y1].substr(x1, x2 - x1);
	std::u32string t = L[y1].substr(x1);
	for (size_t y = y1 + 1; y < y2; ++y) { t += U'\n'; t += L[y]; }
	t += U'\n';
	t += L[y2].substr(0, x2);
	return t;
}

bool Editor::DelSel()
{
	size_t y1, x1, y2, x2;
	if (!SelRange(y1, x1, y2, x2)) { sel = false; return false; }
	L[y1] = L[y1].substr(0, x1) + L[y2].substr(x2);
	L.erase(L.begin() + long(y1) + 1, L.begin() + long(y2) + 1);
	cy = y1; cx = x1; sel = false;
	Modified();
	return true;
}

void Editor::Insert(const std::u32string& t)
{
	DelSel();
	std::u32string tail = L[cy].substr(cx);
	L[cy].erase(cx);
	size_t start = 0;
	for (;;) {
		size_t nl = t.find(U'\n', start);
		std::u32string part = t.substr(start, nl == std::u32string::npos ? std::u32string::npos : nl - start);
		if (!part.empty() && part.back() == U'\r') part.pop_back();
		L[cy] += part;
		if (nl == std::u32string::npos) break;
		L.insert(L.begin() + long(cy) + 1, U"");
		++cy;
		start = nl + 1;
	}
	cx = L[cy].size();
	L[cy] += tail;
	want = vcol(cy, cx);
	Modified();
}

void Editor::Backspace()
{
	if (DelSel()) return;
	if (cx > 0) { L[cy].erase(--cx, 1); }
	else if (cy > 0) { cx = L[cy - 1].size(); L[cy - 1] += L[cy]; L.erase(L.begin() + long(cy)); --cy; }
	else return;
	want = vcol(cy, cx);
	Modified();
}

void Editor::DeleteFwd()
{
	if (DelSel()) return;
	if (cx < L[cy].size()) L[cy].erase(cx, 1);
	else if (cy + 1 < L.size()) { L[cy] += L[cy + 1]; L.erase(L.begin() + long(cy) + 1); }
	else return;
	Modified();
}

bool isWord(char32_t c) { return c == U'_' || (c >= U'0' && c <= U'9') || (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') || c >= 0xC0; }

void Editor::Move(int sc)
{
	bool shift = keys.shift || mark, ctrl = keys.ctrl;
	size_t y1, x1, y2, x2;
	bool hadSel = SelRange(y1, x1, y2, x2);
	if (shift) { if (!sel) { sel = true; ay = cy; ax = cx; } }
	else if (hadSel && (sc == K_LEFT || sc == K_RIGHT)) {
		// sem shift: recolhe a selecao para a ponta
		if (sc == K_LEFT) { cy = y1; cx = x1; } else { cy = y2; cx = x2; }
		sel = false; want = vcol(cy, cx); return;
	} else sel = false;
	bool keepWant = false;
	switch (sc) {
	case K_LEFT:
		if (ctrl) {
			if (cx == 0 && cy > 0) { --cy; cx = L[cy].size(); break; }
			while (cx > 0 && !isWord(L[cy][cx - 1])) --cx;
			while (cx > 0 && isWord(L[cy][cx - 1])) --cx;
		} else if (cx > 0) --cx;
		else if (cy > 0) { --cy; cx = L[cy].size(); }
		break;
	case K_RIGHT:
		if (ctrl) {
			if (cx == L[cy].size() && cy + 1 < L.size()) { ++cy; cx = 0; break; }
			while (cx < L[cy].size() && isWord(L[cy][cx])) ++cx;
			while (cx < L[cy].size() && !isWord(L[cy][cx])) ++cx;
		} else if (cx < L[cy].size()) ++cx;
		else if (cy + 1 < L.size()) { ++cy; cx = 0; }
		break;
	case K_UP: if (cy > 0) { --cy; cx = idxAt(cy, want); } keepWant = true; break;
	case K_DOWN: if (cy + 1 < L.size()) { ++cy; cx = idxAt(cy, want); } keepWant = true; break;
	case K_PGUP:
		cy = cy > textRows - 1 ? cy - (textRows - 1) : 0;
		top = top > textRows - 1 ? top - (textRows - 1) : 0;
		cx = idxAt(cy, want); keepWant = true; break;
	case K_PGDN:
		cy = std::min(L.size() - 1, cy + textRows - 1);
		top = std::min(top + textRows - 1, L.size() > textRows ? L.size() - textRows : 0);
		cx = idxAt(cy, want); keepWant = true; break;
	case K_HOME:
		if (ctrl) { cy = 0; cx = 0; break; }
		{ // "home inteligente": primeiro caractere nao branco, depois coluna 0
			size_t ind = 0;
			while (ind < L[cy].size() && (L[cy][ind] == U' ' || L[cy][ind] == U'\t')) ++ind;
			cx = cx == ind ? 0 : ind;
		}
		break;
	case K_END:
		if (ctrl) cy = L.size() - 1;
		cx = L[cy].size();
		break;
	}
	if (!keepWant) want = vcol(cy, cx);
	lastKind = 0;
}

bool Editor::Find(bool fromNext)
{
	if (findText.empty()) return false;
	auto low = [](char32_t c) { return (c >= U'A' && c <= U'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7) ? c + 32 : c; };
	std::u32string needle;
	for (char32_t c : findText) needle += low(c);
	size_t y = cy, x = fromNext ? cx + 1 : cx;
	for (size_t n = 0; n <= L.size(); ++n) {
		std::u32string hay;
		for (char32_t c : L[y]) hay += low(c);
		size_t p = x <= hay.size() ? hay.find(needle, x) : std::u32string::npos;
		if (p != std::u32string::npos) {
			sel = true; ay = y; ax = p; cy = y; cx = p + needle.size();
			want = vcol(cy, cx);
			// centraliza
			if (cy < top || cy >= top + textRows) top = cy > textRows / 2 ? cy - textRows / 2 : 0;
			msg.clear();
			return true;
		}
		y = (y + 1) % L.size();
		x = 0;
		if (y == 0) SetMsg("busca recomecou do inicio", YELLOW);
	}
	SetMsg("nao encontrado: " + toUtf8(findText), RED);
	return false;
}

void Editor::GotoLine()
{
	std::u32string v;
	Draw();
	if (!PromptLine(scr, keys, "Ir para a linha: ", v)) return;
	unsigned long n = strtoul(toUtf8(v).c_str(), nullptr, 10);
	if (n < 1) return;
	cy = std::min<size_t>(n - 1, L.size() - 1);
	cx = 0; want = 0; sel = false;
	top = cy > textRows / 2 ? cy - textRows / 2 : 0;
}

bool Editor::Save()
{
	std::string out;
	for (size_t i = 0; i < L.size(); ++i) {
		if (i) out += crlf ? "\r\n" : "\n";
		bool wide = false;
		if (!utf8) for (char32_t c : L[i]) if (c > 0xFF) wide = true;
		if (utf8 || wide) out += toUtf8(L[i]);
		else for (char32_t c : L[i]) out += char(c);
	}
	out += ctrlZ;
	std::string tmp = msxText ? path.substr(0, path.rfind('/') + 1) + "MSXPI$$$.TMP" : path + ".~tmp";
	FIL f;
	FRESULT r = f_open(&f, tmp.c_str(), FA_WRITE | FA_CREATE_ALWAYS);
	UINT put = 0;
	if (r == FR_OK) {
		r = f_write(&f, out.data(), UINT(out.size()), &put);
		FRESULT rc = f_close(&f);
		if (r == FR_OK) r = rc;
		if (r == FR_OK && put != out.size()) r = FR_DENIED; // disco cheio
	}
	if (r == FR_OK) {
		FRESULT ru = f_unlink(path.c_str());
		if (ru != FR_OK && ru != FR_NO_FILE) r = ru;
	}
	if (r == FR_OK) r = f_rename(tmp.c_str(), path.c_str());
	if (r != FR_OK) {
		f_unlink(tmp.c_str());
		SetMsg("ERRO ao salvar (FatFs " + std::to_string(int(r)) + ")", RED);
		return false;
	}
	sdcache_flush();
	modified = false; saved = true; isNew = false;
	std::string note;
	if (lower(path).find("msxpi.ini") != std::string::npos) note = "  (vale no proximo boot / Reiniciar)";
	else if (extOf(path) == "xml") note = "  (vale ao trocar/religar a maquina)";
	SetMsg("salvo: " + path + " (" + std::to_string(out.size()) + " bytes)" + note);
	return true;
}

bool Editor::ConfirmExit()
{
	if (!modified) return true;
	Draw();
	char c = Ask(scr, keys, "Arquivo modificado. Salvar antes de sair? (S)im  (N)ao  Esc: continuar editando", "sn");
	if (c == 's') return Save();
	return c == 'n';
}

void Editor::Copy(bool cut)
{
	size_t y1, x1, y2, x2;
	if (SelRange(y1, x1, y2, x2)) {
		g_Clip = SelText();
		g_ClipLine = false;
		if (cut) { Checkpoint(0); DelSel(); }
		mark = false;
		SetMsg(std::string(cut ? "recortado" : "copiado") + " (" + std::to_string(g_Clip.size()) + " caracteres)  -  Ctrl+V cola");
		return;
	}
	// sem selecao: a linha inteira
	g_Clip = L[cy] + U"\n";
	g_ClipLine = true;
	if (cut) {
		Checkpoint(0);
		if (L.size() > 1) { L.erase(L.begin() + long(cy)); if (cy >= L.size()) cy = L.size() - 1; }
		else L[0].clear();
		cx = 0; want = 0; Modified();
	}
	SetMsg(std::string(cut ? "linha recortada" : "linha copiada") + "  -  Ctrl+V cola acima da linha atual");
}

void Editor::Paste()
{
	if (g_Clip.empty()) { SetMsg("nada para colar (copie com Ctrl+C ou recorte com Ctrl+X)", YELLOW); return; }
	Checkpoint(0);
	if (g_ClipLine && !sel) { cx = 0; Insert(g_Clip); cx = 0; want = 0; }
	else Insert(g_Clip);
	lastKind = 0;
	mark = false;
	SetMsg("colado");
}

void Editor::Help()
{
	static const char* const lines[] = {
		"Editor de texto do MSXPi - teclas",
		"",
		"  Setas, PgUp/PgDn, Home/End       mover   (Ctrl+setas: por palavra; Ctrl+Home/End: inicio/fim)",
		"  Shift + movimento                marcar texto",
		"  F4                               liga/desliga a marcacao (marca so com as setas, sem Shift)",
		"  Ctrl+A                           marcar tudo",
		"",
		"  Ctrl+C   ou  Ctrl+Insert         copiar  (sem nada marcado: copia a linha atual)",
		"  Ctrl+X   ou  Shift+Delete        recortar (sem nada marcado: recorta a linha atual)",
		"  Ctrl+V   ou  Shift+Insert        colar   (linha copiada entra acima da linha atual)",
		"  Ctrl+K                           recorta a linha; varios Ctrl+K seguidos juntam as linhas",
		"",
		"  Ctrl+Z / Ctrl+Y                  desfazer / refazer",
		"  Ctrl+F, F3 (ou Ctrl+G)           buscar, proxima ocorrencia",
		"  Ctrl+L                           ir para a linha",
		"  Ctrl+Backspace                   apaga a palavra antes do cursor",
		"  Ctrl+S                           salvar",
		"  Esc (ou Ctrl+Q)                  sair (pergunta se quer salvar); com marcacao: desmarca",
		"",
		"  Acentos (teclado ABNT2): ´ ` ~ ^ e Shift+6 (trema) seguidos da letra.  ´ + c = c cedilha",
		"  A area de transferencia vale entre arquivos: copie num, abra outro e cole.",
		"",
		"Aperte qualquer tecla para voltar.",
	};
	scr.Clear(BLACK);
	unsigned r = 1;
	for (auto l : lines) { scr.Text(2, r, std::string(l), r == 1 ? YELLOW : WHITE, BLACK); ++r; }
	for (;;) { int sc = keys.Next(); if (sc >= 0) break; idle(); }
}

void Editor::Key(int sc)
{
	bool ctrl = keys.ctrl;
	if (sc != K_F3) msg.clear();
	if (keys.shift && !ctrl && sc == K_DEL) { Copy(true); return; }   // Shift+Del
	if (keys.shift && !ctrl && sc == K_INS) { Paste(); return; }      // Shift+Ins
	if (ctrl) {
		switch (sc) {
		case K_INS: Copy(false); return;                              // Ctrl+Ins
		case letter('s'): Save(); return;
		case letter('q'): if (ConfirmExit()) quit = true; return;
		case letter('z'): Undo(); return;
		case letter('y'): Redo(); return;
		case letter('a'): sel = true; ay = 0; ax = 0; cy = L.size() - 1; cx = L[cy].size(); return;
		case letter('c'): Copy(false); return;
		case letter('x'): Copy(true); return;
		case letter('v'): Paste(); return;
		case letter('k'): { // recorta a linha inteira (seguidas acumulam)
			if (sel) { Copy(true); return; }
			if (lastKind != 4) g_Clip.clear();
			g_ClipLine = true;
			Checkpoint(4);
			g_Clip += L[cy] + U"\n";
			if (L.size() > 1) { L.erase(L.begin() + long(cy)); if (cy >= L.size()) cy = L.size() - 1; }
			else L[0].clear();
			cx = 0; want = 0; Modified();
			return;
		}
		case letter('f'): {
			std::u32string v = findText;
			Draw();
			if (PromptLine(scr, keys, "Buscar: ", v) && !v.empty()) { findText = v; Find(false); }
			return;
		}
		case letter('g'): Find(true); return;
		case letter('l'): GotoLine(); return;
		case K_HOME: case K_END: case K_LEFT: case K_RIGHT: case K_UP: case K_DOWN: Move(sc); return;
		case K_BS: { // apaga a palavra antes do cursor
			Checkpoint(0);
			if (DelSel()) return;
			size_t x = cx;
			while (x > 0 && !isWord(L[cy][x - 1])) --x;
			while (x > 0 && isWord(L[cy][x - 1])) --x;
			if (x == cx) { Backspace(); return; }
			L[cy].erase(x, cx - x);
			cx = x; want = vcol(cy, cx); Modified();
			return;
		}
		}
		return;
	}
	switch (sc) {
	case K_ESC:
		if (mark || sel) { mark = false; sel = false; SetMsg("marcacao desfeita"); return; }
		if (ConfirmExit()) quit = true;
		return;
	case K_F10: if (ConfirmExit()) quit = true; return;
	case K_F1: Help(); return;
	case 0x3D: // F4
		mark = !mark;
		if (mark) { sel = true; ay = cy; ax = cx; SetMsg("marcando: mova com as setas, depois Ctrl+C / Ctrl+X (F4 ou Esc desmarca)", YELLOW); }
		else { sel = false; SetMsg("marcacao desligada"); }
		return;
	case K_F3: Find(true); return;
	case K_LEFT: case K_RIGHT: case K_UP: case K_DOWN: case K_HOME: case K_END: case K_PGUP: case K_PGDN:
		Move(sc); return;
	case K_ENTER: case K_KPENTER: {
		Checkpoint(0);
		size_t ind = 0;
		while (ind < cx && ind < L[cy].size() && (L[cy][ind] == U' ' || L[cy][ind] == U'\t')) ++ind;
		Insert(U"\n" + L[cy].substr(0, ind));
		lastKind = 0;
		return;
	}
	case K_BS: Checkpoint(2); Backspace(); mark = false; return;
	case K_DEL: Checkpoint(3); DeleteFwd(); mark = false; return;
	case K_TAB: Checkpoint(1); Insert(indentUnit); return;
	}
	std::u32string t = keys.Text(sc);
	if (!t.empty()) {
		mark = false;
		Checkpoint(sel ? 0 : 1);
		Insert(t);
		if (t.back() == U' ') lastKind = 0; // agrupa o desfazer por palavra
	}
}

int Editor::StateBefore(size_t y) const
{
	// estado multilinha: xml dentro de <!-- -->, md dentro de ```
	int st = 0;
	if (lang == Lang::Xml) {
		for (size_t i = 0; i < y; ++i) {
			const auto& s = L[i];
			size_t p = 0;
			for (;;) {
				if (!st) { p = s.find(U"<!--", p); if (p == std::u32string::npos) break; st = 1; p += 4; }
				else { p = s.find(U"-->", p); if (p == std::u32string::npos) break; st = 0; p += 3; }
			}
		}
	} else if (lang == Lang::Md) {
		for (size_t i = 0; i < y; ++i) if (L[i].compare(0, 3, U"```") == 0) st = !st;
	}
	return st;
}

void Editor::Colorize(size_t, const std::u32string& s, std::vector<uint16_t>& col, int& st) const
{
	col.assign(s.size(), GRAY);
	size_t ind = 0;
	while (ind < s.size() && (s[ind] == U' ' || s[ind] == U'\t')) ++ind;
	switch (lang) {
	case Lang::Plain: return;
	case Lang::Ini:
		if (ind < s.size() && (s[ind] == U'#' || s[ind] == U';')) { std::fill(col.begin(), col.end(), COMMENT); return; }
		if (ind < s.size() && s[ind] == U'[') { std::fill(col.begin(), col.end(), CYAN); return; }
		if (size_t eq = s.find(U'='); eq != std::u32string::npos) {
			for (size_t i = 0; i < eq; ++i) col[i] = YELLOW;
			col[eq] = COMMENT;
		}
		return;
	case Lang::Md:
		if (s.compare(0, 3, U"```") == 0) { st = !st; std::fill(col.begin(), col.end(), GREEN); return; }
		if (st) { std::fill(col.begin(), col.end(), GREEN); return; }
		if (ind < s.size() && s[ind] == U'#') { std::fill(col.begin(), col.end(), YELLOW); return; }
		if (ind + 1 < s.size() && (s[ind] == U'-' || s[ind] == U'*' || s[ind] == U'+') && s[ind + 1] == U' ') col[ind] = CYAN;
		{
			bool code = false;
			for (size_t i = 0; i < s.size(); ++i) { if (s[i] == U'`') code = !code; if (code || s[i] == U'`') col[i] = GREEN; }
		}
		return;
	case Lang::Xml: {
		bool tag = false;
		char32_t quote = 0;
		for (size_t i = 0; i < s.size(); ++i) {
			if (st) {
				col[i] = COMMENT;
				if (s.compare(i, 3, U"-->") == 0) { col[i + 1] = col[i + 2] = col[i]; i += 2; st = 0; }
				continue;
			}
			if (!tag && s.compare(i, 4, U"<!--") == 0) { st = 1; col[i] = COMMENT; continue; }
			if (!tag && s[i] == U'<') { tag = true; col[i] = CYAN; continue; }
			if (tag) {
				if (quote) { col[i] = GREEN; if (s[i] == quote) quote = 0; continue; }
				if (s[i] == U'"' || s[i] == U'\'') { quote = s[i]; col[i] = GREEN; continue; }
				if (s[i] == U'>') { tag = false; col[i] = CYAN; continue; }
				col[i] = (i && (s[i - 1] == U'<' || s[i - 1] == U'/' || (col[i - 1] == CYAN && s[i] != U' '))) ? CYAN : YELLOW;
				if (s[i] == U'=' ) col[i] = GRAY;
				continue;
			}
			col[i] = WHITE;
		}
		return;
	}
	}
}

void Editor::Draw()
{
	unsigned cols = scr.Cols(), rows = scr.Rows();
	textRows = rows > 3 ? rows - 3 : 1;
	gutter = L.size() >= 9999 ? 7 : 6;
	textCols = cols > gutter + 1 ? cols - gutter : 1;
	if (cy < top) top = cy;
	if (cy >= top + textRows) top = cy - textRows + 1;
	size_t vc = vcol(cy, cx);
	if (vc < left) left = vc > 8 ? vc - 8 : 0;
	if (vc >= left + textCols) left = vc - textCols + 9;

	// titulo
	std::string title = " Editor: " + path + (modified ? "  [modificado]" : "") + (isNew ? "  [novo]" : "");
	scr.FillRow(0, BLUE);
	scr.Text(0, 0, title, WHITE, BLUE);

	size_t y1 = 0, x1 = 0, y2 = 0, x2 = 0;
	bool hasSel = SelRange(y1, x1, y2, x2);
	int st = StateBefore(top);
	std::vector<uint16_t> col;
	for (unsigned r = 0; r < textRows; ++r) {
		size_t y = top + r;
		unsigned row = 1 + r;
		if (y >= L.size()) {
			for (unsigned c = 0; c < cols; ++c) scr.Char(c, row, c == gutter - 2 ? U'~' : U' ', DGRAY, BLACK);
			continue;
		}
		char num[16];
		snprintf(num, sizeof num, "%*u ", int(gutter - 1), unsigned(y + 1));
		scr.Text(0, row, std::string(num), y == cy ? GRAY : DGRAY, BLACK);
		const auto& s = L[y];
		Colorize(y, s, col, st);
		// expande tabs para celulas visuais
		size_t v = 0;
		auto put = [&](char32_t ch, uint16_t fg, bool inSel, bool isCur) {
			if (v >= left && v < left + textCols) {
				uint16_t bg = inSel ? SEL : BLACK;
				if (isCur) { scr.Char(gutter + unsigned(v - left), row, ch, BLACK, WHITE); }
				else scr.Char(gutter + unsigned(v - left), row, ch, fg, bg);
			}
			++v;
		};
		for (size_t i = 0; i <= s.size(); ++i) {
			bool inSel = hasSel && ((y > y1 || (y == y1 && i >= x1)) && (y < y2 || (y == y2 && i < x2)));
			bool isCur = y == cy && i == cx;
			if (i == s.size()) {
				// fim da linha: cursor e marca de selecao da quebra
				if (isCur) put(U' ', GRAY, false, true);
				else if (inSel && y != y2) put(U' ', GRAY, true, false);
				break;
			}
			if (s[i] == U'\t') {
				size_t n = (v / TABW + 1) * TABW - v;
				for (size_t k = 0; k < n; ++k) put(U' ', GRAY, inSel, isCur && k == 0);
			} else put(s[i], col[i], inSel, isCur);
		}
		// limpa o resto da linha
		size_t used = v > left ? std::min<size_t>(v - left, textCols) : 0;
		for (unsigned k = unsigned(used); k < textCols; ++k) scr.Char(gutter + k, row, U' ', GRAY, BLACK);
		if (left > 0 && !s.empty()) scr.Char(gutter - 1, row, U'<', YELLOW, BLACK);
		if (v > left + textCols) scr.Char(cols - 1, row, U'>', YELLOW, BLACK);
	}

	// status
	unsigned sr = rows - 2;
	scr.FillRow(sr, BAR);
	char st2[160];
	snprintf(st2, sizeof st2, " Linha %u/%u  Col %u   %s %s%s", unsigned(cy + 1), unsigned(L.size()), unsigned(vcol(cy, cx) + 1),
	         msxText ? "MSX" : utf8 ? "UTF-8" : "Latin-1", crlf ? "CRLF" : "LF", indentUnit == U"\t" ? "  Tab" : "");
	unsigned n = scr.Text(0, sr, std::string(st2), WHITE, BAR);
	if (!msg.empty()) scr.Text(n + 3, sr, msg, msgColor, BAR);
	else if (hasSel) scr.Text(n + 3, sr, std::string(mark ? "[F4 marcando] " : "") + std::to_string(SelText().size()) +
	                         " caracteres marcados  -  Ctrl+C copia, Ctrl+X recorta", YELLOW, BAR);

	unsigned hr = rows - 1;
	scr.FillRow(hr, BLACK);
	scr.Text(0, hr, "F1 Ajuda  ^S Salvar  ^F Buscar  ^Z Desfaz  F4/Shift Marca  ^C Copia  ^X Recorta  ^V Cola  Esc Sai", CYAN, BLACK);
}

bool Editor::Run()
{
	if (!scr.Begin()) return false;
	keys.Reset();
	if (isNew) SetMsg("arquivo novo (sera criado ao salvar)", YELLOW);
	bool dirty = true;
	while (!quit) {
		int sc = keys.Next();
		if (sc >= 0) {
			Key(sc);
			dirty = true;
			continue; // esvazia a fila antes de redesenhar
		}
		if (dirty) { Draw(); dirty = false; }
		idle();
	}
	msxpi_input_flush();
	return saved;
}

} // namespace

bool RunTextEditor(const std::string& path)
{
	Editor ed;
	std::string err;
	if (!ed.Load(path, err)) {
		Screen scr;
		if (!scr.Begin()) return false;
		KeyIn keys;
		keys.Reset();
		unsigned row = scr.Rows() - 2;
		scr.FillRow(row, BAR);
		scr.Text(1, row, path + ": " + err, RED, BAR);
		Ask(scr, keys, "Aperte Esc para voltar", "");
		return false;
	}
	return ed.Run();
}

