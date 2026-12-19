// MSXPi - painel lateral (ver overlay.h)
#include "overlay.h"
#include "kernel.h"

#include <circle/chargenerator.h>
#include <circle/timer.h>

#include <cstring>
#include <strings.h>

namespace {

// Dois tamanhos de tela: 320 linhas (imagem 480x320) ou 480 linhas (imagem 640x480,
// pixel a pixel para os modos de 512 colunas, como WIDTH 80).
unsigned IW = 480;               // largura da imagem do MSX na tela
unsigned BORDER = 48;            // borda lateral do MSX dentro dessa imagem
constexpr unsigned PMAX = 256;   // largura maxima do painel
constexpr unsigned HMAX = 480;   // altura maxima da tela
unsigned SH = 320;               // altura da tela
constexpr unsigned MSG_ROWS = 18; // faixa de mensagens (borda de cima)
constexpr unsigned MSG_MS = 3000;

constexpr uint16_t BG = 0x0841, EDGE = 0x2945, OFF = 0x39E7, WHITE = 0xFFFF, DIM = 0x8410;

struct LedInfo { const char* label; uint16_t color; };
constexpr LedInfo LEDS[OVL_NUM] = {
	{"PWR", 0xF800}, {"CAPS", 0x07E0}, {"KANA", 0x07E0}, {"PAUSA", 0xFFE0},
	{"TURBO", 0xFD20}, {"DISCO", 0xFD20}, {"HD", 0x07FF},
};

CCharGenerator font(Font8x16);
int side = OVL_RIGHT;
bool leds[OVL_NUM];
char msg[64];
uint64_t msgUntil = 0;   // em us
bool msgShown = false;
unsigned fps = 0, frameCount = 0;
uint64_t fpsStart = 0;
volatile uint64_t hdAt = 0;   // ultimo acesso ao HD emulado
char machName[64], machShort[16], vdpName[2][12];
unsigned machRam = 0;
int videoSrc = 0;
bool dirty = true;
uint64_t lastFrame = 0;
uint16_t panel[HMAX][PMAX];
bool geometryOk = false;
// layout: a imagem ocupa [imgX, imgX+480); o painel ocupa [panelX, panelX+PW).
// Se a tela tem sobra lateral (>= 48 colunas), o painel fica nela; senao cobre a
// borda do MSX dentro da imagem.
unsigned W = 480, PW = BORDER, imgX = 0, panelX = 432;
bool outside = false;

void layout(unsigned w)
{
	W = w;
	if (SH == 480) { IW = 640; BORDER = 64; } else { IW = 480; BORDER = 48; }
	unsigned extra = w > IW ? w - IW : 0;
	outside = extra >= BORDER;
	if (side == OVL_OFF) {
		PW = 0; imgX = extra / 2; panelX = 0;
	} else if (outside) {
		PW = extra > PMAX ? PMAX : extra;
		imgX = side == OVL_RIGHT ? 0 : extra;
		panelX = side == OVL_RIGHT ? IW : 0;
	} else {
		PW = BORDER; imgX = extra / 2;
		panelX = side == OVL_RIGHT ? imgX + IW - BORDER : imgX;
	}
	dirty = true;
}

uint64_t nowUs() { return CTimer::GetClockTicks64(); } // CLOCKHZ = 1 MHz

void text(const char* s, unsigned y, uint16_t color)
{
	unsigned len = strlen(s);
	if (len > PW / 8) len = PW / 8;
	unsigned x0 = (PW - len * 8) / 2;
	if (outside && PW >= 64) x0 = 8; // painel largo: alinhado a esquerda
	if (x0 + len * 8 > PW) len = (PW - x0) / 8;
	for (unsigned i = 0; i < len; ++i) {
		for (unsigned py = 0; py < 16 && y + py < SH; ++py) {
			auto bits = font.GetPixelLine(s[i], py);
			for (unsigned px = 0; px < 8; ++px)
				if (font.GetPixel(px, bits)) panel[y + py][x0 + i * 8 + px] = color;
		}
	}
}

// Quebra o nome em linhas de ate n colunas, nas palavras (no maximo 'maxLines')
unsigned wrap(const char* s, unsigned n, char out[][33], unsigned maxLines)
{
	unsigned lines = 0;
	while (*s && lines < maxLines) {
		while (*s == ' ') ++s;
		unsigned len = strlen(s);
		unsigned take = len;
		if (take > n) {
			take = n;
			for (unsigned i = n; i > 0; --i) if (s[i] == ' ') { take = i; break; }
		}
		if (take > 32) take = 32;
		memcpy(out[lines], s, take);
		out[lines][take] = 0;
		++lines;
		s += take;
	}
	return lines;
}

void hline(unsigned y)
{
	for (unsigned x = 4; x + 4 < PW; ++x) panel[y][x] = EDGE;
}

void rebuild()
{
	for (unsigned y = 0; y < SH; ++y) {
		for (unsigned x = 0; x < PW; ++x) panel[y][x] = BG;
		if (PW) panel[y][side == OVL_RIGHT ? 0 : PW - 1] = EDGE; // filete do lado da imagem
	}
	const unsigned cols = PW / 8;
	const bool wide = cols >= 10;
	// topo: a maquina
	unsigned y = 4;
	if (machName[0]) {
		char lines[2][33];
		unsigned n = wide ? wrap(machName, cols - (outside ? 2 : 0), lines, 2) : wrap(machShort, cols, lines, 1);
		if (n == 1) y += 8;
		for (unsigned i = 0; i < n; ++i, y += 16) text(lines[i], y, 0xFFE0);
		y = 42;
		hline(y - 4);
	}
	char buf[24];
	unsigned f = fps > 999 ? 999 : fps;
	snprintf(buf, sizeof buf, "%u", f);
	text("FPS", y, DIM);
	text(buf, y + 16, WHITE);
	y += 40;
	for (int i = 0; i < OVL_NUM; ++i, y += 24) text(LEDS[i].label, y, leds[i] ? LEDS[i].color : OFF);
	// base: RAM e processador(es) de video
	if (machRam || vdpName[0][0]) {
		unsigned rows = 1 + (vdpName[0][0] ? 1 : 0) + (vdpName[1][0] ? 1 : 0);
		unsigned yb = SH - 4 - rows * 18;
		if (yb < y) yb = y; // tela baixa: logo depois dos LEDs
		hline(yb - 4);
		if (machRam % 1024 == 0 && machRam >= 1024) snprintf(buf, sizeof buf, wide ? "RAM %u MB" : "%uM", machRam / 1024);
		else snprintf(buf, sizeof buf, wide ? "RAM %u KB" : "%uK", machRam);
		text(buf, yb + 2, WHITE);
		yb += 18;
		for (int i = 0; i < 2; ++i) {
			if (!vdpName[i][0]) continue;
			bool active = vdpName[1][0] ? videoSrc == i : true;
			if (wide) snprintf(buf, sizeof buf, "%s %s", active ? ">" : " ", vdpName[i]);
			else snprintf(buf, sizeof buf, "%s", vdpName[i]);
			text(buf, yb + 2, active ? 0x07FF : OFF);
			yb += 18;
		}
	}
	dirty = false;
}

void updateClock()
{
	uint64_t t = nowUs();
	bool hd = t - hdAt < 150000;
	if (hd != leds[OVL_HD]) { leds[OVL_HD] = hd; dirty = true; }
	if (t - fpsStart >= 1000000) {
		unsigned n = unsigned((uint64_t(frameCount) * 1000000 + (t - fpsStart) / 2) / (t - fpsStart));
		if (n != fps) { fps = n; dirty = true; }
		frameCount = 0;
		fpsStart = t;
	}
	if (msgShown && t >= msgUntil) msgShown = false;
}

} // namespace

void overlay_set_side(int s)
{
	if (s < OVL_OFF || s > OVL_LEFT) s = OVL_RIGHT;
	side = s;
	layout(W);
}

int overlay_side() { return side; }

int overlay_side_from_name(const char* n)
{
	if (!n) return OVL_RIGHT;
	if (!strcasecmp(n, "left") || !strcasecmp(n, "esquerda")) return OVL_LEFT;
	if (!strcasecmp(n, "off") || !strcasecmp(n, "none") || !strcasecmp(n, "desligado")) return OVL_OFF;
	return OVL_RIGHT;
}

const char* overlay_side_name(int s)
{
	return s == OVL_LEFT ? "left" : s == OVL_OFF ? "off" : "right";
}

void overlay_set_led(int led, bool on)
{
	if (led < 0 || led >= OVL_NUM || leds[led] == on) return;
	leds[led] = on;
	dirty = true;
}

void overlay_message(const char* t)
{
	if (!t) return;
	// uma linha, so ASCII imprimivel (a fonte da Circle e ASCII)
	unsigned n = 0;
	for (const char* p = t; *p && n < sizeof msg - 1; ++p) {
		unsigned char c = *p;
		if (c == '\n' || c == '\r') { if (n) break; else continue; }
		msg[n++] = (c >= 32 && c < 127) ? char(c) : '?';
	}
	msg[n] = 0;
	if (!n) return;
	msgUntil = nowUs() + MSG_MS * 1000ull;
	msgShown = true;
}

extern "C" void msxpi_hd_activity(void)
{
	hdAt = nowUs();
}

void overlay_set_machine(const char* name, const char* shortName, unsigned ramKB,
                         const char* vdp, const char* vdp2)
{
	// a fonte da Circle e ASCII
	auto copy = [](char* d, size_t n, const char* s) {
		size_t i = 0;
		for (; s && *s && i < n - 1; ++s) d[i++] = (*s >= 32 && *s < 127) ? *s : '?';
		d[i] = 0;
	};
	copy(machName, sizeof machName, name);
	copy(machShort, sizeof machShort, shortName);
	copy(vdpName[0], sizeof vdpName[0], vdp);
	copy(vdpName[1], sizeof vdpName[1], vdp2);
	machRam = ramKB;
	dirty = true;
}

void overlay_set_video_source(int which)
{
	if (which == videoSrc) return;
	videoSrc = which;
	dirty = true;
}

void overlay_frame_begin(unsigned w, unsigned h, unsigned* ix, unsigned* x0, unsigned* x1)
{
	unsigned iw = h == 480 ? 640 : 480;
	geometryOk = ((h == 320 || h == 480) && w >= iw && w <= iw + 2 * PMAX);
	lastFrame = nowUs();
	++frameCount;
	updateClock();
	if (!geometryOk) { *ix = 0; *x0 = 0; *x1 = w < iw ? w : iw; return; }
	if (w != W || h != SH) { SH = h; layout(w); }
	if (dirty && PW) rebuild();
	*ix = imgX;
	*x0 = 0;
	*x1 = IW;
	if (side == OVL_OFF || outside) return;
	if (side == OVL_RIGHT) *x1 = IW - BORDER; else *x0 = BORDER;
}

void overlay_row(unsigned y, uint16_t* row)
{
	if (!geometryOk || y >= SH) return;
	// colunas fora da imagem e do painel: preto
	for (unsigned x = 0; x < W; ) {
		if (x == imgX) { x += IW; continue; }
		if (PW && x == panelX) { x += PW; continue; }
		row[x++] = 0;
	}
	if (PW) memcpy(row + panelX, panel[y], PW * sizeof(uint16_t));
	if (!msgShown || y >= MSG_ROWS) return;
	// faixa de mensagem sobre a borda de cima da imagem, fora do painel
	unsigned areaX = imgX, areaW = IW;
	if (PW && !outside) { areaW -= BORDER; if (side == OVL_LEFT) areaX += BORDER; }
	unsigned len = strlen(msg);
	if (len > areaW / 8 - 1) len = areaW / 8 - 1;
	unsigned tx = areaX + (areaW - len * 8) / 2;
	for (unsigned x = tx - 4; x < tx + len * 8 + 4; ++x) row[x] = 0x0000;
	if (y < 1 || y > 16) return;
	unsigned py = y - 1;
	for (unsigned i = 0; i < len; ++i) {
		auto bits = font.GetPixelLine(msg[i], py);
		for (unsigned px = 0; px < 8; ++px)
			if (font.GetPixel(px, bits)) row[tx + i * 8 + px] = 0xFFE0;
	}
}

void overlay_service()
{
	if (side == OVL_OFF || !geometryOk) return;
	bool wasDirty = dirty;
	updateClock();
	// imagem parada (pausa): redesenha so o painel, direto na tela
	if (!(dirty || wasDirty) || nowUs() - lastFrame < 100000) return;
	CBcmFrameBuffer* fb = CKernel::Get()->FrameBuffer();
	if (!fb || fb->GetWidth() != W || fb->GetHeight() != SH) return;
	rebuild();
	auto* base = reinterpret_cast<uint8_t*>(uintptr_t(fb->GetBuffer()));
	for (unsigned y = 0; y < SH; ++y)
		memcpy(reinterpret_cast<uint16_t*>(base + y * fb->GetPitch()) + panelX, panel[y], PW * sizeof(uint16_t));
}
