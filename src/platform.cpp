// MSXPi - implementacao das funcoes msxpi_* (ponte openMSX/shim SDL <-> Circle)
#include "kernel.h"
#include "input.h"
#include "msxpi_platform.h"
#include "overlay.h"
#include "sdcache.h"
#include "network.h"

#include <algorithm>
#include <string>
#include <circle/chargenerator.h>
#include <circle/logger.h>
#include <circle/synchronize.h>
#include <circle/util.h>

#include <cerrno>
#include <cmath>
#include <string>
#include <cstring>
#include <cstdio>
#include <ctime>
#include <sys/types.h>

// ------------------------------------------------------------------ tempo

extern "C" uint64_t msxpi_time_ns(void)
{
	return CTimer::GetClockTicks64() * (1000000000ull / CLOCKHZ);
}

extern "C" void msxpi_delay_us(uint32_t us)
{
	// com a rede ligada a espera vira tempo para as tarefas de rede
	if (us >= 50 && net_sleep_us(us)) return;
	// laco ocioso: interrupcoes (USB, som) continuam sendo atendidas
	uint64_t end = CTimer::GetClockTicks64() + uint64_t(us) * CLOCKHZ / 1000000u;
	while (CTimer::GetClockTicks64() < end) {
		asm volatile("yield");
	}
}

extern "C" void msxpi_yield(void)
{
	asm volatile("yield");
}

// newlib-circle nao traz nanosleep/usleep/sleep (std::this_thread::sleep_for usa nanosleep)
extern "C" int nanosleep(const struct timespec* req, struct timespec* rem)
{
	if (!req || req->tv_nsec < 0 || req->tv_nsec >= 1000000000L) { errno = EINVAL; return -1; }
	uint64_t us = uint64_t(req->tv_sec) * 1000000u + uint64_t(req->tv_nsec) / 1000u;
	while (us > 0) {
		uint32_t chunk = us > 1000000u ? 1000000u : uint32_t(us);
		msxpi_delay_us(chunk);
		us -= chunk;
	}
	if (rem) { rem->tv_sec = 0; rem->tv_nsec = 0; }
	return 0;
}
extern "C" int usleep(useconds_t us) { msxpi_delay_us(us); return 0; }
extern "C" unsigned sleep(unsigned s) { msxpi_delay_us(s * 1000000u); return 0; }

// sem usuarios/permissoes no bare-metal
struct passwd;
extern "C" struct passwd* getpwnam(const char*) { return nullptr; }
extern "C" struct passwd* getpwuid(uid_t) { return nullptr; }
extern "C" uid_t getuid(void) { return 0; }
extern "C" mode_t umask(mode_t) { return 022; }

// ------------------------------------------------------------------- log

extern "C" void msxpi_log(const char* text)
{
	CLogger::Get()->Write("openmsx", LogNotice, "%s", text);
}

// ----------------------------------------------------------------- video

static inline uint32_t avg888(uint32_t a, uint32_t b)
{
	// media por canal sem estouro (pixels ABGR: R no byte baixo)
	return ((a & 0xFEFEFEu) >> 1) + ((b & 0xFEFEFEu) >> 1);
}

static inline uint16_t to565(uint32_t p)
{
	uint32_t r = p & 0xFF, g = (p >> 8) & 0xFF, b = (p >> 16) & 0xFF;
	return uint16_t(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

// colunas da tela preenchidas pela imagem (o resto e do painel do overlay)
static unsigned s_ImgX = 0, s_X0 = 0, s_X1 = 480;

// 320 pixels -> 480 (cada par a,b vira a, (a+b)/2, b); so as colunas [s_X0, s_X1)
static void scaleLine(const uint32_t* src, uint16_t* dst, unsigned dstWidth)
{
	if (dstWidth == 480) {
		unsigned xe = s_X1 * 2 / 3;
		dst += s_X0;
		for (unsigned x = s_X0 * 2 / 3; x < xe; x += 2) {
			uint32_t a = src[x], b = src[x + 1];
			dst[0] = to565(a);
			dst[1] = to565(avg888(a, b));
			dst[2] = to565(b);
			dst += 3;
		}
	} else { // largura qualquer: vizinho mais proximo
		for (unsigned x = 0; x < dstWidth; ++x) dst[x] = to565(src[x * 320 / dstWidth]);
	}
}

static void blendLine(const uint32_t* a, const uint32_t* b, uint32_t* out)
{
	for (unsigned x = 0; x < 320; ++x) out[x] = avg888(a[x], b[x]);
}

// Vigia da emulacao: onde o laco principal esta e quando saiu o ultimo quadro.
// Lidos pela interrupcao do timer (CKernel::BootStepTimer), que avisa na tela
// se a imagem parar por mais de 2 s.
volatile const char* g_MSXPiWhere = "inicio";
volatile unsigned g_MSXPiLastFrameTick = 0;
volatile unsigned g_MSXPiFrames = 0;

extern "C" void msxpi_where(const char* where) { g_MSXPiWhere = where; }

extern "C" void msxpi_video_present(const uint32_t* const* lines, int numLines)
{
	g_MSXPiLastFrameTick = CTimer::Get()->GetTicks();
	g_MSXPiFrames = g_MSXPiFrames + 1;
	CBcmFrameBuffer* fb = CKernel::Get()->FrameBuffer();
	if (!fb || numLines <= 0) return;
	auto* base = reinterpret_cast<uint8_t*>(uintptr_t(fb->GetBuffer()));
	unsigned pitch = fb->GetPitch();
	unsigned W = fb->GetWidth(), H = fb->GetHeight();
	static uint32_t mix[320];
	overlay_frame_begin(W, H, &s_ImgX, &s_X0, &s_X1);
	auto row = [&](unsigned y) { return reinterpret_cast<uint16_t*>(base + y * pitch); };
	auto img = [&](unsigned y) { return row(y) + s_ImgX; };
	const unsigned IW = (H == 320 && W >= 480) ? 480 : W; // largura da imagem do MSX

	if (H == 320 && numLines == 240) {
		// 240 -> 320 linhas: cada grupo de 3 vira 4 (s0, s1, (s1+s2)/2, s2)
		for (unsigned g = 0; g < 80; ++g) {
			const uint32_t* s0 = lines[g * 3 + 0];
			const uint32_t* s1 = lines[g * 3 + 1];
			const uint32_t* s2 = lines[g * 3 + 2];
			unsigned y = g * 4;
			scaleLine(s0, img(y + 0), IW); overlay_row(y + 0, row(y + 0));
			scaleLine(s1, img(y + 1), IW); overlay_row(y + 1, row(y + 1));
			blendLine(s1, s2, mix);
			scaleLine(mix, img(y + 2), IW); overlay_row(y + 2, row(y + 2));
			scaleLine(s2, img(y + 3), IW); overlay_row(y + 3, row(y + 3));
		}
	} else {
		for (unsigned y = 0; y < H; ++y) {
			scaleLine(lines[y * unsigned(numLines) / H], img(y), IW);
			overlay_row(y, row(y));
		}
	}
}

extern "C" int msxpi_video_hires(void)
{
	CBcmFrameBuffer* fb = CKernel::Get()->FrameBuffer();
	return fb && fb->GetHeight() == 480 && fb->GetWidth() >= 640;
}

static inline void convertLine(const uint32_t* src, uint16_t* dst, unsigned x0, unsigned x1)
{
	for (unsigned x = x0; x < x1; ++x) dst[x] = to565(src[x]);
}

extern "C" void msxpi_video_present_hi(const uint32_t* const* lines, int numLines)
{
	g_MSXPiLastFrameTick = CTimer::Get()->GetTicks();
	g_MSXPiFrames = g_MSXPiFrames + 1;
	CBcmFrameBuffer* fb = CKernel::Get()->FrameBuffer();
	if (!fb || (numLines != 240 && numLines != 480)) return;
	auto* base = reinterpret_cast<uint8_t*>(uintptr_t(fb->GetBuffer()));
	unsigned pitch = fb->GetPitch();
	unsigned W = fb->GetWidth(), H = fb->GetHeight();
	if (H != 480 || W < 640) return;
	unsigned ix, x0, x1;
	overlay_frame_begin(W, H, &ix, &x0, &x1);
	auto row = [&](unsigned y) { return reinterpret_cast<uint16_t*>(base + y * pitch); };
	for (unsigned y = 0; y < 480; ++y) {
		uint16_t* img = row(y) + ix;
		if (numLines == 240 && (y & 1)) {
			// linha dobrada: copia a de cima (ja convertida)
			memcpy(img + x0, row(y - 1) + ix + x0, (x1 - x0) * sizeof(uint16_t));
		} else {
			convertLine(lines[numLines == 480 ? y : y / 2], img, x0, x1);
		}
		overlay_row(y, row(y));
	}
}

extern "C" void msxpi_video_flush(void)
{
	DataSyncBarrier();
}

static CCharGenerator s_Font(Font8x16);

void CKernel::DrawTextLine(const char* s, unsigned y, uint16_t color, bool clearRow)
{
	if (!m_pFrameBuffer || !s) return;
	auto* base = reinterpret_cast<uint8_t*>(uintptr_t(m_pFrameBuffer->GetBuffer()));
	unsigned pitch = m_pFrameBuffer->GetPitch();
	unsigned W = m_pFrameBuffer->GetWidth(), H = m_pFrameBuffer->GetHeight();
	unsigned cw = s_Font.GetCharWidth(), ch = s_Font.GetCharHeight();
	if (y + ch > H) return;
	if (clearRow) memset(base + y * pitch, 0, pitch * ch);
	unsigned len = strlen(s);
	if (len * cw > W) len = W / cw;
	unsigned x0 = (W - len * cw) / 2;
	for (unsigned i = 0; i < len; ++i) {
		for (unsigned py = 0; py < ch; ++py) {
			auto line = s_Font.GetPixelLine(s[i], py);
			auto* row = reinterpret_cast<uint16_t*>(base + (y + py) * pitch) + x0 + i * cw;
			for (unsigned px = 0; px < cw; ++px) {
				if (s_Font.GetPixel(px, line)) row[px] = color;
			}
		}
	}
}

// Logos acima do titulo na tela inicial
struct BootLogo { unsigned w, h; const uint16_t* px; };
#include "logos.inc"

static void DrawLogo(CBcmFrameBuffer* fb, const BootLogo& l, unsigned x, unsigned y)
{
	if (x + l.w > fb->GetWidth() || y + l.h > fb->GetHeight()) return;
	auto* base = reinterpret_cast<uint8_t*>(uintptr_t(fb->GetBuffer()));
	for (unsigned r = 0; r < l.h; ++r)
		memcpy(base + (y + r) * fb->GetPitch() + x * 2, l.px + r * l.w, l.w * 2);
}

// usado pelo menu de escolha do emulador
void DrawOpenMSXLogo(unsigned x, unsigned y, unsigned* w, unsigned* h, bool draw)
{
	*w = logoOpenMSX.w;
	*h = logoOpenMSX.h;
	if (draw) DrawLogo(CKernel::Get()->FrameBuffer(), logoOpenMSX, x, y);
}

void CKernel::ShowPowerOff(bool unsaved)
{
	StatusText("Powering off", unsaved ? "WARNING: some data could not be written to the card." : "All data has been saved to the card.");
	if (m_pFrameBuffer) DrawTextLine("It is now safe to turn off the power.", m_pFrameBuffer->GetHeight() / 2 + 32, 0x07E0, false);
}

void CKernel::StatusText(const char* pLine1, const char* pLine2)
{
	if (!m_pFrameBuffer) return;
	auto* base = reinterpret_cast<uint8_t*>(uintptr_t(m_pFrameBuffer->GetBuffer()));
	unsigned H = m_pFrameBuffer->GetHeight();
	memset(base, 0, m_pFrameBuffer->GetPitch() * H);
	// titulo em uma ou mais linhas (separadas por \n), logo acima do meio da tela
	std::string t = pLine1 ? pLine1 : "";
	unsigned rows = 1 + unsigned(std::count(t.begin(), t.end(), '\n')), step = s_Font.GetCharHeight() + 4;
	unsigned y = H / 2 - 24 - (rows - 1) * step;
	if (t == MSXPI_TITLE && y >= logoPi.h + 16) { // MSX a esquerda, Raspberry Pi a direita
		const unsigned gap = 28, top = y - 16 - logoPi.h;
		unsigned x = (m_pFrameBuffer->GetWidth() - logoMSX.w - gap - logoPi.w) / 2;
		DrawLogo(m_pFrameBuffer, logoMSX, x, top + (logoPi.h - logoMSX.h) / 2);
		DrawLogo(m_pFrameBuffer, logoPi, x + logoMSX.w + gap, top);
	}
	for (size_t p = 0; p <= t.size(); y += step) {
		size_t e = std::min(t.find('\n', p), t.size());
		DrawTextLine(t.substr(p, e - p).c_str(), y, 0xFFFF, false);
		p = e + 1;
	}
	bool title = t == MSXPI_TITLE;
	std::replace(t.begin(), t.end(), '\n', ' ');
	DrawTextLine(pLine2, H / 2 + 4, 0xBDF7, false);
	if (title) { // abaixo da mensagem: openMSX e as geracoes do MSX (o rodape usa os ultimos 44 pontos)
		unsigned W = m_pFrameBuffer->GetWidth(), top = H / 2 + 26, room = H - 44 - top, need = logoOpenMSX.h + 8 + logoGen.h;
		if (room >= need && W >= logoGen.w) {
			top += std::min((room - need) / 2, 24u);
			DrawLogo(m_pFrameBuffer, logoOpenMSX, (W - logoOpenMSX.w) / 2, top);
			DrawLogo(m_pFrameBuffer, logoGen, (W - logoGen.w) / 2, top + logoOpenMSX.h + 8);
		}
	}
	m_Logger.Write("msxpi", LogNotice, "%s: %s", t.c_str(), pLine2 ? pLine2 : "");
}

// Chamado pelo Circle antes de parar o sistema (excecao da CPU, assert, LogPanic):
// mostra as ultimas linhas do log na tela, ja que normalmente so iriam para a serial.
void CKernel::PanicHandler()
{
	CKernel* k = s_pThis;
	if (!k || !k->m_pFrameBuffer) return;
	k->m_pBootStep = nullptr;
	static char text[8192];
	int len = 0, r;
	static char chunk[1024];
	while ((r = CLogger::Get()->Read(chunk, sizeof chunk, TRUE)) > 0) {
		if (len + r > int(sizeof text) - 1) { // guarda so o final
			int drop = len + r - (int(sizeof text) - 1);
			if (drop > len) drop = len;
			memmove(text, text + drop, len - drop); len -= drop;
			if (r > int(sizeof text) - 1) r = int(sizeof text) - 1;
		}
		memcpy(text + len, chunk, r); len += r;
	}
	text[len] = 0;
	// remove sequencias de cor ANSI
	int w = 0;
	for (int i = 0; i < len; ++i) {
		if (text[i] == '\x1B') { while (i < len && !((text[i] >= 'A' && text[i] <= 'Z') || (text[i] >= 'a' && text[i] <= 'z'))) ++i; continue; }
		text[w++] = text[i];
	}
	text[w] = 0;
	// ultimas linhas, cortadas na largura da tela
	const unsigned H = k->m_pFrameBuffer->GetHeight(), W = k->m_pFrameBuffer->GetWidth();
	const unsigned maxLines = (H - 40) / 16, cols = W / 8;
	const char* starts[64]; unsigned nl = 0;
	for (int i = w - 1, end = w; i >= -1 && nl < maxLines && nl < 64; --i) {
		if (i < 0 || text[i] == '\n') {
			if (end - (i + 1) > 1) starts[nl++] = text + i + 1;
			if (i >= 0) text[i] = 0;
			end = i;
		}
	}
	auto* base = reinterpret_cast<uint8_t*>(uintptr_t(k->m_pFrameBuffer->GetBuffer()));
	memset(base, 0, k->m_pFrameBuffer->GetPitch() * H);
	k->DrawTextLine("MSXPi parou com erro (ultimas mensagens):", 4, 0xF800, false);
	unsigned y = 28;
	for (unsigned i = nl; i-- > 0; y += 16) {
		char line[128]; unsigned j = 0;
		for (const char* p = starts[i]; *p && j < cols && j < sizeof(line) - 1; ++p) line[j++] = (*p == '\r') ? ' ' : *p;
		line[j] = 0;
		// alinhado a esquerda: completa com espacos ate a largura
		while (j < cols && j < sizeof(line) - 1) line[j++] = ' ';
		line[j] = 0;
		k->DrawTextLine(line, y, 0xFFFF, false);
	}
}

void CKernel::BootStep(const char* pStep)
{
	if (pStep == m_pBootStep) return; // mesmo passo (ex.: laco de espera): continua contando
	m_nBootStepStart = m_Timer.GetTicks();
	m_pBootStep = pStep;
	m_Logger.Write("msxpi", LogNotice, "passo: %s", pStep);
	if (!m_bBootTimer) {
		m_bBootTimer = true;
		m_Timer.StartKernelTimer(HZ / 2, BootStepTimer, this, nullptr);
	}
	BootStepTimer(0, this, nullptr); // desenha ja (o timer re-agenda sozinho)
}

void CKernel::BootDetail(const char* pText)
{
	strncpy(m_BootDetail, pText ? pText : "", sizeof(m_BootDetail) - 1);
	m_BootDetail[sizeof(m_BootDetail) - 1] = 0;
	if (m_pBootStep) BootStepTimer(0, this, nullptr);
}

void CKernel::BootStepsDone()
{
	m_pBootStep = nullptr; // o timer para de se re-agendar
}

void CKernel::StartWatchdog()
{
	m_nBootStepStart = m_Timer.GetTicks();
	m_bWatchdog = true;
	m_pBootStep = nullptr;
	if (!m_bBootTimer) {
		m_bBootTimer = true;
		m_Timer.StartKernelTimer(HZ / 2, BootStepTimer, this, nullptr);
	}
}

void CKernel::StopWatchdog() { m_bWatchdog = false; }

void CKernel::BootStepTimer(TKernelTimerHandle hTimer, void* pParam, void*)
{
	auto* k = static_cast<CKernel*>(pParam);
	const char* step = k->m_pBootStep;
	if (!k->m_pFrameBuffer) return;
	if (!step) {
		if (!k->m_bWatchdog) { k->m_bBootTimer = false; return; }
		// modo vigia: emulacao rodando; so escreve se a imagem parou
		unsigned now = k->m_Timer.GetTicks();
		unsigned last = g_MSXPiLastFrameTick;
		if (last == 0) last = k->m_nBootStepStart;
		if (now - last > 2 * HZ) {
			char wbuf[96]; unsigned n = 0;
			const char* pre = "no picture for ";
			for (const char* p = pre; *p; ++p) wbuf[n++] = *p;
			unsigned secs = (now - last) / HZ; char num[12]; unsigned d = 0;
			do { num[d++] = char('0' + secs % 10); secs /= 10; } while (secs && d < sizeof(num));
			while (d) wbuf[n++] = num[--d];
			const char* mid = "s, frames=";
			for (const char* p = mid; *p; ++p) wbuf[n++] = *p;
			unsigned fr = g_MSXPiFrames; d = 0;
			do { num[d++] = char('0' + fr % 10); fr /= 10; } while (fr && d < sizeof(num));
			while (d) wbuf[n++] = num[--d];
			wbuf[n] = 0;
			unsigned H = k->m_pFrameBuffer->GetHeight();
			k->DrawTextLine(wbuf, H - 40, 0xFFE0, true);
			const char* w = (const char*)g_MSXPiWhere;
			k->DrawTextLine(w ? w : "?", H - 20, 0x07FF, true);
		}
		if (hTimer) k->m_Timer.StartKernelTimer(HZ / 2, BootStepTimer, k, nullptr);
		return;
	}
	// roda na interrupcao: nada de snprintf/malloc (podem esperar por travas
	// que o codigo interrompido esta segurando)
	unsigned secs = (k->m_Timer.GetTicks() - k->m_nBootStepStart) / HZ;
	char buf[96];
	unsigned n = 0;
	for (const char* p = step; *p && n < sizeof(buf) - 16; ++p) buf[n++] = *p;
	char num[12]; unsigned d = 0;
	do { num[d++] = char('0' + secs % 10); secs /= 10; } while (secs && d < sizeof(num));
	buf[n++] = ' '; buf[n++] = '(';
	while (d) buf[n++] = num[--d];
	buf[n++] = 's'; buf[n++] = ')'; buf[n] = 0;
	unsigned H = k->m_pFrameBuffer->GetHeight();
	k->DrawTextLine(buf, H - 40, 0xFFE0, true); // amarelo, no rodape
	k->DrawTextLine(k->m_BootDetail, H - 20, 0x07FF, true); // ciano: detalhe
	if (hTimer) k->m_Timer.StartKernelTimer(HZ / 2, BootStepTimer, k, nullptr);
}

// ---------------------------------------------------------------- entrada

static constexpr unsigned RING = 256;
static msxpi_input_event s_Ring[RING];
static volatile unsigned s_Head = 0; // escrito pela IRQ
static volatile unsigned s_Tail = 0; // escrito pelo laco principal
static volatile bool s_MenuRequested = false;
static int s_Layout = 1;
static int s_MenuScancode = 0x45; // F12

void msxpi_input_push(const msxpi_input_event& ev)
{
	unsigned h = s_Head;
	unsigned next = (h + 1) % RING;
	if (next == s_Tail) return; // fila cheia: descarta
	s_Ring[h] = ev;
	DataMemBarrier();
	s_Head = next;
}

void msxpi_input_flush()
{
	s_Tail = s_Head;
}

extern "C" int msxpi_input_next(msxpi_input_event* ev)
{
	unsigned t = s_Tail;
	if (t == s_Head) return 0;
	DataMemBarrier();
	*ev = s_Ring[t];
	s_Tail = (t + 1) % RING;
	return 1;
}

extern "C" void msxpi_platform_poll(void)
{
	CKernel::Get()->PollDevices();
	sdcache_service();
	net_service();
}

extern "C" int msxpi_menu_scancode(void) { return s_MenuScancode; }
extern "C" void msxpi_request_menu(void) { s_MenuRequested = true; }
static volatile bool s_ConsoleRequested = false;
extern "C" void msxpi_request_console(void) { s_ConsoleRequested = true; }
bool msxpi_console_requested() { return s_ConsoleRequested; }
void msxpi_console_clear_request() { s_ConsoleRequested = false; }
extern "C" int msxpi_keyboard_layout(void) { return s_Layout; }
bool msxpi_menu_requested() { return s_MenuRequested; }
void msxpi_menu_clear_request() { s_MenuRequested = false; }

void msxpi_input_configure(int layout, int menuScancode)
{
	s_Layout = layout;
	if (menuScancode > 0) s_MenuScancode = menuScancode;
}

int msxpi_scancode_from_name(const char* name)
{
	if (!name) return 0;
	if ((name[0] == 'F' || name[0] == 'f') && name[1] >= '1' && name[1] <= '9') {
		int n = atoi(name + 1);
		if (n >= 1 && n <= 12) return 0x3A + (n - 1);
	}
	if (!strcasecmp(name, "PAUSE")) return 0x48;
	if (!strcasecmp(name, "SCROLLLOCK")) return 0x47;
	if (!strcasecmp(name, "PRINTSCREEN")) return 0x46;
	if (!strcasecmp(name, "MENU") || !strcasecmp(name, "APPLICATION")) return 0x65;
	return 0;
}

// ----------------------------------------------------------------- audio

static bool s_AudioPaused = false;
static bool s_AudioStalled = false;
static uint64_t s_AudioWritten = 0; // quadros aceitos pelo dispositivo desde a abertura

extern "C" int msxpi_audio_open(int freq, int frames)
{
	(void)frames;
	CKernel* k = CKernel::Get();
	if (k->Config().audio == "none") return 0; // sem som: o openMSX usa o driver nulo
	if (!k->OpenSound(unsigned(freq))) return 0;
	CSoundBaseDevice* s = k->Sound();
	s_AudioWritten = uint64_t(s->GetQueueFramesAvail()); // Circle: "Avail" = quadros na fila
	return int(k->SoundRate());
}

extern "C" void msxpi_audio_close(void) { CKernel::Get()->CloseSound(); }

extern "C" int msxpi_audio_write(const float* frames, int numFrames)
{
	CSoundBaseDevice* s = CKernel::Get()->Sound();
	if (!s || s_AudioPaused || numFrames <= 0) return numFrames;
	if (s_AudioStalled) return numFrames;
	int bytes = s->Write(frames, size_t(numFrames) * 2 * sizeof(float));
	int n = bytes > 0 ? bytes / int(2 * sizeof(float)) : 0;
	s_AudioWritten += uint64_t(n);
	// audio=both: as mesmas amostras no P2. Os dois relogios nao sao identicos:
	// se a fila do P2 encher, descarta (nunca segura o principal).
	if (CSoundBaseDevice* s2 = CKernel::Get()->Sound2(); s2 && n > 0) {
		unsigned q2 = s2->GetQueueFramesAvail(); // quadros esperando na fila do P2
		if (q2 + unsigned(n) < s2->GetQueueSizeFrames() * 2 / 3)
			s2->Write(frames, size_t(n) * 2 * sizeof(float));
	}
	return n;
}

// Se o dispositivo de som nao consumir a fila (DMA/PWM parado), o openMSX ficaria
// para sempre esperando espaco (SDLSoundDriver::uploadBuffer). Fila parada por
// 300 ms => som desligado: as amostras passam a ser descartadas.
extern "C" int msxpi_audio_queued(void)
{
	CSoundBaseDevice* s = CKernel::Get()->Sound();
	if (!s || s_AudioStalled) return 0;
	int queued = int(s->GetQueueFramesAvail()); // Circle: "Avail" = quadros na fila, ainda nao tocados
	// total ja tocado = total gravado - o que ainda esta na fila
	uint64_t consumed = s_AudioWritten - uint64_t(queued);
	static uint64_t lastConsumed = 0;
	static unsigned since = 0;
	unsigned now = CTimer::Get()->GetTicks();
	if (queued == 0 || consumed != lastConsumed || s_AudioPaused) {
		since = now;
		lastConsumed = consumed;
	} else if (now - since > HZ * 3 / 10) {
		s_AudioStalled = true;
		CLogger::Get()->Write("msxpi", LogError,
			"Som travado (fila parada em %d quadros, ativo=%d): audio desligado", queued, int(s->IsActive()));
		return 0;
	}
	if (queued > 0) msxpi_where("audio: esperando a fila de som");
	return queued;
}

extern "C" void msxpi_audio_clear(void) {}

// Teste de som do menu: escala de 5 notas (~2 s) nas saidas abertas. Devolve
// uma frase para a tela. Libera o "som travado" se o dispositivo tocar.
// Atencao: no Circle GetQueueFramesAvail() = quadros NA FILA (nao o espaco livre).
// Nunca demora mais que ~4 s, mesmo com o dispositivo parado.
std::string msxpi_audio_test()
{
	CKernel* k = CKernel::Get();
	CSoundBaseDevice* devs[2] = {k->Sound(), k->Sound2()};
	if (!devs[0]) return k->Config().audio == "none" ? "O som esta desligado nas opcoes (Audio)." : "Nenhuma saida de som abriu (veja o log).";
	const unsigned rate = k->SoundRate();
	static const float notes[] = {523.25f, 659.25f, 783.99f, 1046.5f, 783.99f};
	constexpr unsigned CH = 256;
	float buf[CH * 2];
	double phase = 0;
	bool dead[2] = {false, false};   // fila nao andou: desiste dessa saida
	bool played[2] = {false, false}; // a fila andou ao menos uma vez
	auto freeFrames = [](CSoundBaseDevice* s) { return s->GetQueueSizeFrames() - s->GetQueueFramesAvail(); };
	const unsigned start = CTimer::Get()->GetTicks();
	for (float f : notes) {
		unsigned total = rate * 2 / 5; // 0,4 s por nota
		for (unsigned done = 0; done < total; done += CH) {
			for (unsigned i = 0; i < CH; ++i) {
				unsigned t = done + i;
				float env = t >= total ? 0.0f : t < 400 ? t / 400.0f : t > total - 800 ? float(total - t) / 800.0f : 1.0f; // sem estalo
				float v = 0.35f * env * float(sin(phase));
				phase += 2 * 3.14159265358979 * f / rate;
				if (phase > 6.283185307) phase -= 6.283185307;
				buf[2 * i] = buf[2 * i + 1] = v;
			}
			for (int d = 0; d < 2; ++d) {
				CSoundBaseDevice* s = devs[d];
				if (!s || dead[d]) continue;
				unsigned q0 = s->GetQueueFramesAvail();
				unsigned t0 = CTimer::Get()->GetTicks();
				while (freeFrames(s) < CH) { // fila cheia: espera tocar (no maximo 0,3 s)
					if (CTimer::Get()->GetTicks() - t0 > HZ * 3 / 10) { dead[d] = true; break; }
					msxpi_delay_us(1000);
				}
				if (s->GetQueueFramesAvail() < q0) played[d] = true;
				if (!dead[d]) s->Write(buf, sizeof buf);
			}
			if (CTimer::Get()->GetTicks() - start > HZ * 4) break; // trava de seguranca
		}
	}
	// a fila tem de esvaziar: senao o dispositivo nao esta tocando
	bool playing[2] = {false, false};
	for (int d = 0; d < 2; ++d) {
		CSoundBaseDevice* s = devs[d];
		if (!s) continue;
		unsigned before = s->GetQueueFramesAvail();
		unsigned t0 = CTimer::Get()->GetTicks();
		while (before > 0 && s->GetQueueFramesAvail() == before && CTimer::Get()->GetTicks() - t0 < HZ / 2) msxpi_delay_us(1000);
		playing[d] = !dead[d] && (played[d] || s->GetQueueFramesAvail() < before);
	}
	if (playing[0]) s_AudioStalled = false;
	std::string out = std::string("Saidas: ") + k->SoundOutputs() + " (" + std::to_string(rate) + " Hz). ";
	if (!devs[1]) out += playing[0] ? "Tocou a escala?" : "O dispositivo NAO consumiu o som (travado).";
	else out += std::string("HDMI ") + (playing[0] ? "ok" : "TRAVADO") + ", P2 " + (playing[1] ? "ok" : "TRAVADO") + ". Tocou a escala?";
	return out;
}

bool msxpi_audio_stalled() { return s_AudioStalled; }
extern "C" void msxpi_audio_pause(int pause) { s_AudioPaused = pause != 0; }
