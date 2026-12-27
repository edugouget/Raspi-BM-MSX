// MSXPi - escolha do emulador: 1 openMSX, 2 TIC-80
#include "launcher.h"
#include "kernel.h"
#include "textscreen.h"

#include <algorithm>
#include <cstring>

using namespace txt;

void DrawOpenMSXLogo(unsigned x, unsigned y, unsigned* w, unsigned* h, bool draw); // platform.cpp

namespace {

struct Canvas
{
	uint8_t* base;
	unsigned pitch, W, H;
	CCharGenerator font{Font8x16};

	void Rect(int x, int y, int w, int h, uint16_t c)
	{
		for (int r = std::max(y, 0); r < std::min(y + h, int(H)); ++r) {
			auto* p = reinterpret_cast<uint16_t*>(base + unsigned(r) * pitch);
			for (int i = std::max(x, 0); i < std::min(x + w, int(W)); ++i) p[i] = c;
		}
	}
	// texto com fundo transparente, ampliado 'k' vezes; 'colors' por letra (repete a ultima)
	void Text(int x, int y, const char* s, int k, const uint16_t* colors, unsigned ncolors)
	{
		for (unsigned i = 0; s[i]; ++i, x += 8 * k)
			for (unsigned py = 0; py < 16; ++py) {
				auto bits = font.GetPixelLine(s[i], py);
				for (unsigned px = 0; px < 8; ++px)
					if (font.GetPixel(px, bits)) Rect(x + int(px) * k, y + int(py) * k, k, k, colors[std::min(i, ncolors - 1)]);
			}
	}
	void Text(int x, int y, const char* s, uint16_t c) { Text(x, y, s, 1, &c, 1); }
	void Center(int y, const char* s, uint16_t c) { Text((int(W) - int(strlen(s)) * 8) / 2, y, s, c); }
};

constexpr int CARD_H = 88, GAP = 12;

void draw(Canvas& c, int sel)
{
	int cw = std::min(int(c.W) - 40, 440), x = (int(c.W) - cw) / 2;
	int y = (int(c.H) - (2 * CARD_H + GAP)) / 2;
	c.Center(y - 34, "Choose the emulator", WHITE);
	for (int i = 0; i < 2; ++i, y += CARD_H + GAP) {
		bool on = i == sel;
		c.Rect(x, y, cw, CARD_H, on ? WHITE : DGRAY);
		c.Rect(x + 2, y + 2, cw - 4, CARD_H - 4, BLACK); // fundo preto, como o dos logos
		const char num[] = {char('1' + i), 0};
		const uint16_t numColor = on ? YELLOW : GRAY;
		c.Text(x + 18, y + CARD_H / 2 - 16, num, 2, &numColor, 1);
		const char* sub;
		if (i == 0) {
			unsigned lw, lh;
			DrawOpenMSXLogo(0, 0, &lw, &lh, false);
			DrawOpenMSXLogo(unsigned(x + (cw - int(lw)) / 2), unsigned(y + 8), &lw, &lh, true);
			sub = "MSX, MSX2, MSX2+ and turbo R";
		} else {
			static const uint16_t pal[] = {0xB1EA, 0xEBEA, 0xFE6E, 0xA783, 0x3DAC, 0x3B79}; // paleta do TIC-80 (Sweetie 16)
			c.Text(x + (cw - 6 * 24) / 2, y + 8, "TIC-80", 3, pal, 6);
			sub = "Fantasy computer: play, code, draw, compose";
		}
		c.Text(x + (cw - int(strlen(sub)) * 8) / 2, y + CARD_H - 24, sub, on ? WHITE : GRAY);
	}
	c.Center(y + 4, "1 / 2  or  arrows + Enter        F10: power off", GRAY);
}

} // namespace

Launch RunLauncher(int sel)
{
	CBcmFrameBuffer* fb = CKernel::Get()->FrameBuffer();
	if (!fb) return Launch::OpenMSX;
	Canvas c{reinterpret_cast<uint8_t*>(uintptr_t(fb->GetBuffer())), fb->GetPitch(), fb->GetWidth(), fb->GetHeight()};
	memset(c.base, 0, c.pitch * c.H);
	KeyIn keys;
	keys.Reset();
	draw(c, sel);
	for (;;) {
		switch (keys.Next()) {
		case 0x1E: case 0x59: return Launch::OpenMSX; // 1
		case 0x1F: case 0x5A: return Launch::Tic80;   // 2
		case K_UP: case K_DOWN: case K_TAB: draw(c, sel = !sel); break;
		case K_ENTER: case K_KPENTER: case 0x2C: return sel ? Launch::Tic80 : Launch::OpenMSX;
		case K_F10: return Launch::PowerOff;
		default: idle();
		}
	}
}
