// MSXPi - tela de texto em tela cheia (ver textscreen.h)
#include "textscreen.h"
#include "kernel.h"
#include "input.h"
#include <fatfs/ff.h>

#include <algorithm>
#include <cstring>

namespace txt {

std::u32string fromUtf8(const std::string& s, bool* valid)
{
	std::u32string out;
	out.reserve(s.size());
	bool ok = true;
	for (size_t i = 0; i < s.size();) {
		unsigned char c = (unsigned char)s[i];
		if (c < 0x80) { out += char32_t(c); ++i; continue; }
		int n = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
		char32_t cp = n == 1 ? (c & 0x1F) : n == 2 ? (c & 0x0F) : (c & 0x07);
		bool good = n > 0;
		if (good) {
			for (int k = 1; k <= n; ++k) {
				if (i + size_t(k) >= s.size() || ((unsigned char)s[i + k] & 0xC0) != 0x80) { good = false; break; }
				cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
			}
		}
		if (good && cp >= 0x80) { out += cp; i += size_t(n) + 1; }
		else { out += char32_t(c); ++i; ok = false; }
	}
	if (valid) *valid = ok;
	return out;
}

std::string toUtf8(const std::u32string& s)
{
	std::string out;
	out.reserve(s.size());
	for (char32_t c : s) {
		if (c < 0x80) out += char(c);
		else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 0x3F)); }
		else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
		else { out += char(0xF0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 0x3F)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
	}
	return out;
}

std::u32string fromOem(const std::string& s)
{
	std::u32string u;
	for (unsigned char c : s) {
		WCHAR w = c < 0x80 ? c : ff_oem2uni(c, FF_CODE_PAGE);
		u += w ? char32_t(w) : U'?';
	}
	return u;
}

std::string toOem(const std::u32string& s)
{
	std::string o;
	for (char32_t c : s) {
		if (c < 0x80) o += char(c);
		else { WCHAR w = ff_uni2oem(c, FF_CODE_PAGE); o += w ? char(w) : '_'; }
	}
	return o;
}

bool Screen::Begin()
{
	CBcmFrameBuffer* fb = CKernel::Get()->FrameBuffer();
	if (!fb) return false;
	base = reinterpret_cast<uint8_t*>(uintptr_t(fb->GetBuffer()));
	pitch = fb->GetPitch();
	cols = fb->GetWidth() / 8;
	rows = fb->GetHeight() / 16;
	return base && cols && rows;
}

void Screen::Clear(uint16_t bg)
{
	for (unsigned r = 0; r < rows; ++r) FillRow(r, bg);
}

void Screen::FillRow(unsigned row, uint16_t bg)
{
	if (row >= rows) return;
	for (unsigned y = row * 16; y < row * 16 + 16; ++y) {
		auto* p = reinterpret_cast<uint16_t*>(base + y * pitch);
		for (unsigned x = 0; x < cols * 8; ++x) p[x] = bg;
	}
}

void Screen::Char(unsigned col, unsigned row, char32_t c, uint16_t fg, uint16_t bg)
{
	if (col >= cols || row >= rows) return;
	if (c < 32 || (c >= 0x7F && c < 0xA0) || c > 0xFF) c = c == '\t' ? ' ' : (c > 0xFF ? '?' : ' ');
	unsigned x0 = col * 8;
	for (unsigned py = 0; py < 16; ++py) {
		auto bits = font.GetPixelLine(char(c), py);
		auto* p = reinterpret_cast<uint16_t*>(base + (row * 16 + py) * pitch) + x0;
		for (unsigned px = 0; px < 8; ++px) p[px] = font.GetPixel(px, bits) ? fg : bg;
	}
}

unsigned Screen::Text(unsigned col, unsigned row, const std::u32string& s, uint16_t fg, uint16_t bg)
{
	unsigned n = 0;
	for (char32_t c : s) {
		if (col + n >= cols) break;
		Char(col + n, row, c, fg, bg);
		++n;
	}
	return n;
}

// ---------------------------------------------------------------- teclado
uint64_t nowMs() { return msxpi_time_ns() / 1000000u; }

void KeyIn::Reset() { held = -1; shift = ctrl = alt = false; dead = 0; msxpi_input_flush(); }

int KeyIn::Next()
{
	msxpi_input_event ev;
	while (msxpi_input_next(&ev)) {
		if (ev.type != MSXPI_IN_KEY) continue;
		int sc = ev.scancode;
		bool down = ev.down != 0;
		switch (sc) {
		case 0xE1: case 0xE5: shift = down; continue;
		case 0xE0: case 0xE4: ctrl = down; continue;
		case 0xE2: case 0xE6: alt = down; continue;
		}
		if (!down) { if (sc == held) held = -1; continue; }
		if (sc == 0x39) { caps = !caps; continue; }
		bool repeat = sc != K_ESC && sc != K_ENTER && sc != K_KPENTER && !(sc >= K_F1 && sc <= 0x45) &&
		              !(ctrl && sc != letter('z') && sc != letter('y') && sc != letter('k') &&
		                sc != K_LEFT && sc != K_RIGHT && sc != K_UP && sc != K_DOWN &&
		                sc != K_BS && sc != K_DEL);
		held = repeat ? sc : -1;
		next = nowMs() + 450;
		return sc;
	}
	if (held >= 0 && nowMs() >= next) { next = nowMs() + 35; return held; }
	return -1;
}

char32_t KeyIn::Char(int sc) const
{
	if (ctrl || alt) return 0;
	if (msxpi_keyboard_layout() == 1 && sc == 0x33) return (shift != caps) ? U'Ç' : U'ç';
	int c = msxpi_key_char(sc, shift, caps);
	return (c >= 32 && c < 127) ? char32_t(c) : 0;
}

namespace {

char32_t compose(char32_t dead, char32_t c)
{
	struct Row { char32_t dead; const char32_t* from; const char32_t* to; };
	static const Row rows[] = {
		{U'\u00B4', U"aeiouyAEIOUYcC", U"\u00E1\u00E9\u00ED\u00F3\u00FA\u00FD\u00C1\u00C9\u00CD\u00D3\u00DA\u00DD\u00E7\u00C7"},
		{U'`', U"aeiouAEIOU", U"\u00E0\u00E8\u00EC\u00F2\u00F9\u00C0\u00C8\u00CC\u00D2\u00D9"},
		{U'~', U"aonAON", U"\u00E3\u00F5\u00F1\u00C3\u00D5\u00D1"},
		{U'^', U"aeiouAEIOU", U"\u00E2\u00EA\u00EE\u00F4\u00FB\u00C2\u00CA\u00CE\u00D4\u00DB"},
		{U'\u00A8', U"aeiouyAEIOU", U"\u00E4\u00EB\u00EF\u00F6\u00FC\u00FF\u00C4\u00CB\u00CF\u00D6\u00DC"},
	};
	for (auto& r : rows) {
		if (r.dead != dead) continue;
		for (size_t i = 0; r.from[i]; ++i) if (r.from[i] == c) return r.to[i];
	}
	return 0;
}

// acento sozinho (tecla morta + espaco), como no Linux
char32_t spacing(char32_t dead)
{
	switch (dead) {
	case U'\u00B4': return U'\'';
	case U'\u00A8': return U'"';
	default: return dead;
	}
}

} // namespace

std::u32string KeyIn::Text(int sc)
{
	if (ctrl || alt) { dead = 0; return U""; }
	char32_t d = 0;
	if (msxpi_keyboard_layout() == 1) {
		if (sc == 0x2F) d = shift ? U'`' : U'\u00B4';       // tecla ´ `
		else if (sc == 0x34) d = shift ? U'^' : U'~';        // tecla ~ ^
		else if (sc == 0x23 && shift) d = U'\u00A8';        // Shift+6 = trema
	}
	if (d) {
		std::u32string out;
		if (dead) out += spacing(dead); // duas teclas mortas: a primeira sai sozinha
		dead = d;
		return out;
	}
	char32_t c = Char(sc);
	if (!c) { dead = 0; return U""; }
	if (!dead) return std::u32string(1, c);
	char32_t pend = dead;
	dead = 0;
	if (c == U' ') return std::u32string(1, spacing(pend));
	if (char32_t r = compose(pend, c)) return std::u32string(1, r);
	return std::u32string{spacing(pend), c};
}

void idle()
{
	msxpi_platform_poll();
	msxpi_delay_us(4000);
}

// Linha de entrada na ultima linha da tela. Enter = true, Esc = false.
bool PromptLine(Screen& scr, KeyIn& keys, const std::string& label, std::u32string& val, bool hidden)
{
	size_t cur = val.size();
	bool dirty = true;
	bool mask = hidden;
	for (;;) {
		if (dirty) {
			unsigned row = scr.Rows() - 1;
			scr.FillRow(row, BAR);
			unsigned n = scr.Text(0, row, label, YELLOW, BAR);
			unsigned avail = scr.Cols() > n + 2 ? scr.Cols() - n - 1 : 1;
			size_t off = cur >= avail ? cur - avail + 1 : 0;
			scr.Text(n, row, mask ? std::u32string(std::min(val.size() - off, size_t(avail)), U'*') : val.substr(off, avail), WHITE, BAR);
			scr.Char(n + unsigned(cur - off), row, cur < val.size() ? (mask ? U'*' : val[cur]) : U' ', BLACK, WHITE);
			dirty = false;
		}
		int sc = keys.Next();
		if (sc < 0) { idle(); continue; }
		dirty = true;
		switch (sc) {
		case K_ENTER: case K_KPENTER: return true;
		case K_ESC: return false;
		case K_BS: if (cur) val.erase(--cur, 1); continue;
		case K_DEL: if (cur < val.size()) val.erase(cur, 1); continue;
		case K_LEFT: if (cur) --cur; continue;
		case K_RIGHT: if (cur < val.size()) ++cur; continue;
		case K_HOME: cur = 0; continue;
		case K_END: cur = val.size(); continue;
		case K_F2: if (hidden) mask = !mask; continue; // mostra/esconde a senha
		}
		if (keys.ctrl && sc == letter('u')) { val.clear(); cur = 0; continue; }
		std::u32string t = keys.Text(sc);
		val.insert(cur, t);
		cur += t.size();
	}
}

// Pergunta de uma tecla na ultima linha; devolve a letra (minuscula) ou 0 (Esc)
char Ask(Screen& scr, KeyIn& keys, const std::string& msg, const char* accepted)
{
	unsigned row = scr.Rows() - 1;
	scr.FillRow(row, BAR);
	scr.Text(0, row, msg, YELLOW, BAR);
	for (;;) {
		int sc = keys.Next();
		if (sc < 0) { idle(); continue; }
		if (sc == K_ESC) return 0;
		if (sc >= 0x04 && sc <= 0x1D) {
			char c = char('a' + sc - 0x04);
			if (strchr(accepted, c)) return c;
		}
	}
}


} // namespace txt
