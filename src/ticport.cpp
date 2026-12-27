// MSXPi - TIC-80 sobre o Circle: video, som, teclado, mouse, area de transferencia
// e rede (tic80.com, para o SURF). O estudio vem pronto em build/libtic80.a
// (mk/tic80.mk); aqui ficam so as funcoes que o TIC-80 pede ao sistema.
#include "ticport.h"

#include "http.h"
#include "input.h"
#include "kernel.h"
#include "msxpi_platform.h"
#include "network.h"
#include "sdcache.h"
#include "textscreen.h"

#include <circle/logger.h>
#include <circle/sched/task.h>
#include <fatfs/ff.h>

#include <algorithm>
#include <csetjmp>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <sys/types.h>
#include <vector>

#include "studio/system.h"
extern "C" {
#include "studio/net.h"
}

extern volatile unsigned g_MSXPiLastFrameTick, g_MSXPiFrames;
extern "C" void msxpi_where(const char* where);

namespace {

// ---------------------------------------------------------------- video

struct Video
{
	uint8_t* base = nullptr;
	unsigned pitch = 0, W = 0, H = 0;
	bool integer = false, valid = false;
	double scale = 1;                       // pontos da tela por ponto do TIC-80
	int ox = 0, oy = 0;                     // canto da imagem de 240x136 na tela
	std::vector<uint8_t> mapX, mapY;        // ponto da tela -> ponto do quadro de 256x144
	std::vector<uint16_t> line;
	uint32_t prev[TIC80_FULLHEIGHT][TIC80_FULLWIDTH];

	bool Setup(bool wantInteger)
	{
		CBcmFrameBuffer* fb = CKernel::Get()->FrameBuffer();
		if (!fb) return false;
		if (base && integer == wantInteger) return true;
		base = reinterpret_cast<uint8_t*>(uintptr_t(fb->GetBuffer()));
		pitch = fb->GetPitch(); W = fb->GetWidth(); H = fb->GetHeight();
		integer = wantInteger;
		scale = std::min(double(W) / TIC80_WIDTH, double(H) / TIC80_HEIGHT);
		if (integer && scale >= 1) scale = double(int(scale));
		ox = (int(W) - int(TIC80_WIDTH * scale + 0.5)) / 2;
		oy = (int(H) - int(TIC80_HEIGHT * scale + 0.5)) / 2;
		// em volta da imagem aparece a borda do TIC-80 (a ultima linha/coluna se repete)
		auto fill = [&](std::vector<uint8_t>& m, unsigned n, int off, int margin, int full) {
			m.resize(n);
			for (unsigned i = 0; i < n; ++i) {
				double p = (int(i) - off + 0.5) / scale;
				m[i] = uint8_t(std::clamp(margin + int(p < 0 ? p - 1 : p), 0, full - 1));
			}
		};
		fill(mapX, W, ox, TIC80_MARGIN_LEFT, TIC80_FULLWIDTH);
		fill(mapY, H, oy, TIC80_MARGIN_TOP, TIC80_FULLHEIGHT);
		line.assign(W, 0);
		valid = false;
		return true;
	}

	void Present(const uint32_t* screen)
	{
		g_MSXPiLastFrameTick = CTimer::Get()->GetTicks();
		g_MSXPiFrames = g_MSXPiFrames + 1;
		uint16_t row[TIC80_FULLWIDTH];
		int ready = -1; // linha do TIC-80 que esta em 'line'
		bool same[TIC80_FULLHEIGHT];
		for (int y = 0; y < TIC80_FULLHEIGHT; ++y) {
			const uint32_t* src = screen + y * TIC80_FULLWIDTH;
			same[y] = valid && !memcmp(prev[y], src, sizeof prev[y]);
			if (!same[y]) memcpy(prev[y], src, sizeof prev[y]);
		}
		valid = true;
		for (unsigned y = 0; y < H; ++y) {
			int sy = mapY[y];
			if (same[sy]) continue; // nada mudou nesta linha
			if (sy != ready) {
				const uint32_t* s = prev[sy];
				for (int x = 0; x < TIC80_FULLWIDTH; ++x) {
					uint32_t p = s[x];
					row[x] = uint16_t(((p & 0xF8) << 8) | ((p >> 5) & 0x7E0) | ((p >> 19) & 0x1F));
				}
				for (unsigned x = 0; x < W; ++x) line[x] = row[mapX[x]];
				ready = sy;
			}
			memcpy(base + y * pitch, line.data(), W * 2);
		}
		msxpi_video_flush();
	}
};

// -------------------------------------------------------------- teclado

// scancode HID -> tecla do TIC-80 (posicao no teclado americano)
tic_key keyFromHid(int sc)
{
	if (sc >= 0x04 && sc <= 0x1D) return tic_key(tic_key_a + (sc - 0x04));
	if (sc >= 0x1E && sc <= 0x26) return tic_key(tic_key_1 + (sc - 0x1E));
	if (sc >= 0x3A && sc <= 0x45) return tic_key(tic_key_f1 + (sc - 0x3A));
	if (sc >= 0x59 && sc <= 0x61) return tic_key(tic_key_numpad1 + (sc - 0x59));
	switch (sc) {
	case 0x27: return tic_key_0;
	case 0x28: return tic_key_return;
	case 0x29: return tic_key_escape;
	case 0x2A: return tic_key_backspace;
	case 0x2B: return tic_key_tab;
	case 0x2C: return tic_key_space;
	case 0x2D: return tic_key_minus;
	case 0x2E: return tic_key_equals;
	case 0x2F: return tic_key_leftbracket;
	case 0x30: return tic_key_rightbracket;
	case 0x31: case 0x32: return tic_key_backslash;
	case 0x33: return tic_key_semicolon;
	case 0x34: return tic_key_apostrophe;
	case 0x35: return tic_key_grave;
	case 0x36: return tic_key_comma;
	case 0x37: return tic_key_period;
	case 0x38: return tic_key_slash;
	case 0x39: return tic_key_capslock;
	case 0x49: return tic_key_insert;
	case 0x4A: return tic_key_home;
	case 0x4B: return tic_key_pageup;
	case 0x4C: return tic_key_delete;
	case 0x4D: return tic_key_end;
	case 0x4E: return tic_key_pagedown;
	case 0x4F: return tic_key_right;
	case 0x50: return tic_key_left;
	case 0x51: return tic_key_down;
	case 0x52: return tic_key_up;
	case 0x54: return tic_key_numpaddivide;
	case 0x55: return tic_key_numpadmultiply;
	case 0x56: return tic_key_numpadminus;
	case 0x57: return tic_key_numpadplus;
	case 0x58: return tic_key_numpadenter;
	case 0x62: return tic_key_numpad0;
	case 0x63: return tic_key_numpadperiod;
	case 0xE0: case 0xE4: return tic_key_ctrl;
	case 0xE1: case 0xE5: return tic_key_shift;
	case 0xE2: return tic_key_alt;
	}
	return tic_key_unknown;
}

// No ABNT2 a pontuacao muda de lugar: vale o caractere da tecla, para que atalhos
// e key() dos jogos encontrem [ ] ; / etc. onde estao impressos.
tic_key keyFor(int sc)
{
	if (msxpi_keyboard_layout() == 1) {
		switch (msxpi_key_char(sc, 0, 0)) {
		case '[':  return tic_key_leftbracket;
		case ']':  return tic_key_rightbracket;
		case '\\': return tic_key_backslash;
		case ';':  return tic_key_semicolon;
		case '\'': return tic_key_apostrophe;
		case '/':  return sc == 0x54 ? tic_key_numpaddivide : tic_key_slash;
		}
		if (sc == 0x33 || sc == 0x2F || sc == 0x34) return tic_key_unknown; // cedilha e teclas mortas
	}
	return keyFromHid(sc);
}

// a fonte do TIC-80 so tem ASCII: letra acentuada vira a letra sem acento
char toAscii(char32_t c)
{
	if (c >= 32 && c < 127) return char(c);
	static const char plain[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"; // U+00C0..U+00FF
	return c >= 0xC0 && c <= 0xFF ? plain[c - 0xC0] : 0;
}

struct Input
{
	txt::KeyIn text;                 // modificadores, acentos e layout
	bool hid[256] = {};              // teclas apertadas, por scancode
	bool state[tic_keys_count] = {}, pressed[tic_keys_count] = {};
	int held = -1;
	uint64_t next = 0;
	std::deque<char> chars;          // texto digitado, um caractere por quadro
	double mx = TIC80_WIDTH / 2, my = TIC80_HEIGHT / 2;
	int rx = 0, ry = 0, wheel = 0;
	unsigned buttons = 0, clicked = 0;
	bool moved = false;              // so mostra o cursor depois do primeiro movimento

	void Type(int sc) { for (char32_t c : text.Text(sc)) if (char a = toAscii(c); a && chars.size() < 64) chars.push_back(a); }

	void Poll(double scale)
	{
		msxpi_input_event ev;
		while (msxpi_input_next(&ev)) {
			if (ev.type == MSXPI_IN_MOUSE) {
				mx = std::clamp(mx + ev.dx / scale, 0.0, TIC80_WIDTH - 1.0);
				my = std::clamp(my + ev.dy / scale, 0.0, TIC80_HEIGHT - 1.0);
				rx += ev.dx; ry += ev.dy; wheel += ev.wheel;
				buttons = unsigned(ev.buttons); clicked |= buttons; moved = true;
				continue;
			}
			if (ev.type != MSXPI_IN_KEY || ev.scancode < 0 || ev.scancode > 255) continue;
			int sc = ev.scancode;
			bool down = ev.down != 0;
			hid[sc] = down;
			if (tic_key k = keyFor(sc); k != tic_key_unknown) {
				state[k] = down;
				if (down) pressed[k] = true;
			}
			text.shift = hid[0xE1] || hid[0xE5];
			text.ctrl = hid[0xE0] || hid[0xE4];
			text.alt = hid[0xE2];
			state[tic_key_shift] = text.shift;
			state[tic_key_ctrl] = text.ctrl;
			if (sc == 0x39) { if (down) text.caps = !text.caps; continue; }
			if (sc >= 0xE0) continue;
			if (!down) { if (sc == held) held = -1; continue; }
			Type(sc);
			held = sc;
			next = txt::nowMs() + 400;
		}
		if (held >= 0 && txt::nowMs() >= next) { Type(held); next = txt::nowMs() + 50; }
	}

	tic80_input Frame(bool relative)
	{
		tic80_input in;
		memset(&in, 0, sizeof in);
		int n = 0;
		for (int i = 1; i < tic_keys_count && n < TIC80_KEY_BUFFER; ++i)
			if (state[i] || pressed[i]) in.keyboard.keys[n++] = tic_key(i);
		memset(pressed, 0, sizeof pressed);
		unsigned b = buttons | clicked; // clique mais curto que um quadro tambem conta
		in.mouse.left = b & 1; in.mouse.right = (b >> 1) & 1; in.mouse.middle = (b >> 2) & 1;
		in.mouse.scrolly = std::clamp(wheel, -31, 31);
		in.mouse.relative = relative;
		if (relative) {
			in.mouse.rx = s8(std::clamp(rx, -127, 127));
			in.mouse.ry = s8(std::clamp(ry, -127, 127));
		} else if (moved) {
			in.mouse.x = u8(TIC80_MARGIN_LEFT + int(mx));
			in.mouse.y = u8(TIC80_MARGIN_TOP + int(my));
		}
		rx = ry = wheel = 0; clicked = 0;
		return in;
	}
};

Input* g_In = nullptr;
std::string g_Clip;

// ------------------------------------------------------------------ som

struct Audio
{
	int rate = 0;
	std::vector<float> buf;

	void Open() { rate = msxpi_audio_open(44100, 0); }
	void Close() { if (rate) msxpi_audio_close(); }
	void Play(const s16* s, int count)
	{
		if (!rate) return;
		buf.resize(size_t(count));
		for (int i = 0; i < count; ++i) buf[size_t(i)] = s[i] * (1.0f / 32768);
		msxpi_audio_write(buf.data(), count / 2); // fila cheia: descarta o resto
	}
};

// ----------------------------------------------------------------- saida

// exit()/abort() dentro do TIC-80 (ex.: os.exit() num cartucho) nao podem parar o
// Pi: voltam para o menu. Trocados por estes nomes em mk/tic80.mk.
jmp_buf g_Quit;

} // namespace

extern "C" {

[[noreturn]] void msxpi_tic_exit(int) { longjmp(g_Quit, 1); }
[[noreturn]] void msxpi_tic__exit(int) { longjmp(g_Quit, 1); }
[[noreturn]] void msxpi_tic__Exit(int) { longjmp(g_Quit, 1); }
[[noreturn]] void msxpi_tic_abort(void) { longjmp(g_Quit, 1); }
// o estudio repete o console na saida padrao, que aqui e a serial (lenta)
int msxpi_tic_printf(const char*, ...) { return 0; }
int msxpi_tic_puts(const char*) { return 0; }
int msxpi_tic_putchar(int c) { return c; }
int msxpi_tic_system(const char*) { return -1; }
// FAT: sem permissoes nem data de acesso
int chmod(const char*, mode_t) { return 0; }
struct utimbuf;
int utime(const char*, const struct utimbuf*) { return 0; }

void tic_sys_clipboard_set(const char* text) { g_Clip = text ? text : ""; }
bool tic_sys_clipboard_has() { return !g_Clip.empty(); }
char* tic_sys_clipboard_get() { return strdup(g_Clip.c_str()); }
void tic_sys_clipboard_free(const char* text) { free(const_cast<char*>(text)); }
u64 tic_sys_counter_get() { return msxpi_time_ns() / 1000; }
u64 tic_sys_freq_get() { return 1000000; }
bool tic_sys_fullscreen_get() { return true; }
void tic_sys_fullscreen_set(bool) {}
void tic_sys_title(const char*) {}
void tic_sys_open_path(const char*) {}
void tic_sys_open_url(const char*) {}
void tic_sys_update_config() {}
void tic_sys_preseed()
{
	srand(unsigned(msxpi_time_ns() / 1000));
	rand();
}
bool tic_sys_keyboard_text(char* text)
{
	*text = g_In && !g_In->chars.empty() ? g_In->chars.front() : '\0';
	return true;
}
void tic_sys_default_mapping(tic_mapping* mapping)
{
	static const tic_key keys[] = {tic_key_up, tic_key_down, tic_key_left, tic_key_right,
	                               tic_key_z, tic_key_x, tic_key_a, tic_key_s};
	for (size_t i = 0; i < std::size(keys); ++i) mapping->data[i] = keys[i];
}

} // extern "C"

// ------------------------------------------------------------------ rede
//
// O estudio pede enderecos (lista do SURF, capas, cartuchos) e recebe a resposta
// por callback dentro do quadro. Cada pedido roda numa tarefa do Circle, um por vez.

namespace {

struct NetJob
{
	std::string url, body;
	net_get_callback cb = nullptr;
	void* data = nullptr;
	int status = 0;
	uint64_t got = 0, total = 0, shown = 0;
	bool ok = false;
	volatile bool done = false, cancel = false;
};
using JobPtr = std::shared_ptr<NetJob>;

class NetTask : public CTask
{
public:
	explicit NetTask(JobPtr j) : CTask(0x40000), job(std::move(j)) { SetName("tic80net"); }
	void Run() override
	{
		{
			HttpReply re;
			NetJob* j = job.get();
			j->ok = http_fetch(j->url, j->body, re, [j](uint64_t d, uint64_t t) { j->got = d; j->total = t; return !j->cancel; }, 16u << 20);
			j->status = re.status;
			if (!j->ok && !j->cancel) CLogger::Get()->Write("tic80", LogWarning, "%s: %s", j->url.c_str(), re.error.c_str());
		}
		job->done = true;
		job.reset(); // a tarefa e apagada pelo agendador, sem mais uso da memoria
	}
private:
	JobPtr job;
};

} // namespace

struct tic_net
{
	std::string host;
	std::deque<JobPtr> jobs;
	bool running = false;
};

extern "C" {

tic_net* tic_net_create(const char* host)
{
	auto* n = new tic_net;
	n->host = host;
	return n;
}

void tic_net_get(tic_net* net, const char* url, net_get_callback callback, void* calldata)
{
	auto j = std::make_shared<NetJob>();
	j->url = net->host + url;
	j->cb = callback;
	j->data = calldata;
	net->jobs.push_back(j);
}

void tic_net_start(tic_net*) {}

void tic_net_end(tic_net* net)
{
	if (net->jobs.empty()) return;
	JobPtr j = net->jobs.front();
	if (!net->running) {
		net->running = true;
		if (net_started()) new NetTask(j);
		else j->done = true; // sem rede: responde com erro
		return;
	}
	net_get_data d;
	memset(&d, 0, sizeof d);
	d.calldata = j->data;
	d.url = j->url.c_str();
	if (!j->done) {
		if (j->total && j->got != j->shown) {
			j->shown = j->got;
			d.type = net_get_data::net_get_progress;
			d.progress.size = s32(j->got);
			d.progress.total = s32(j->total);
			j->cb(&d);
		}
		return;
	}
	net->jobs.pop_front(); // antes do callback, que pode pedir outro endereco
	net->running = false;
	if (j->ok) {
		d.type = net_get_data::net_get_done;
		d.done.size = s32(j->body.size());
		d.done.data = reinterpret_cast<u8*>(j->body.data());
	} else {
		d.type = net_get_data::net_get_error;
		d.error.code = j->status;
	}
	j->cb(&d);
}

void tic_net_close(tic_net* net)
{
	if (net->running && !net->jobs.empty()) {
		JobPtr j = net->jobs.front();
		j->cancel = true;
		for (uint64_t end = txt::nowMs() + 3000; !j->done && txt::nowMs() < end;) txt::idle();
	}
	delete net;
}

} // extern "C"

// -------------------------------------------------------- laco principal

// Prepara /tic80. Os arquivos da v0.2.0 (/msxpi/tic80) sao levados para la, sem
// copiar; se as duas pastas tiverem arquivos, ficam como estao.
static void PrepareFolder()
{
	FILINFO fi;
	if (f_stat(MSXPI_TIC80_OLD, &fi) == FR_OK && (fi.fattrib & AM_DIR) &&
	    f_unlink(MSXPI_TIC80_OLD) != FR_OK) { // f_unlink so apaga pasta vazia
		f_unlink(MSXPI_TIC80);
		FRESULT r = f_rename(MSXPI_TIC80_OLD, MSXPI_TIC80);
		CLogger::Get()->Write("tic80", r == FR_OK ? LogNotice : LogWarning, "%s -> %s: %d", MSXPI_TIC80_OLD, MSXPI_TIC80, int(r));
	}
	f_mkdir(MSXPI_TIC80);
}

void RunTic80()
{
	auto* k = CKernel::Get();
	k->BootStep("TIC-80: starting");
	PrepareFolder();
	auto video = std::make_unique<Video>();
	auto in = std::make_unique<Input>();
	auto audio = std::make_unique<Audio>();
	if (!video->Setup(false)) { k->BootStepsDone(); return; }
	in->text.Reset();
	g_In = in.get();
	k->BootStep("TIC-80: opening the sound output");
	audio->Open();
	http_log_enable(false); // o SURF faz um pedido por capa: sem registro no cartao

	static Studio* volatile s_Studio;
	s_Studio = nullptr;
	if (!setjmp(g_Quit)) {
		k->BootStep("TIC-80: opening the studio");
		static char arg0[] = "tic80";
		char* argv[] = {arg0, nullptr};
		// o som ja sai na frequencia do dispositivo, sem conversao
		s_Studio = studio_create(1, argv, audio->rate ? audio->rate : 44100, TIC80_PIXEL_COLOR_RGBA8888,
		                         MSXPI_TIC80, 4, tic_layout_qwerty);
		Studio* st = s_Studio;
		k->BootStepsDone();
		k->StartWatchdog();
		msxpi_where("TIC-80");
		constexpr int64_t FRAME = 1000000000ll / TIC80_FRAMERATE;
		int64_t due = int64_t(msxpi_time_ns());
		while (!studio_alive(st)) {
			msxpi_platform_poll();
			video->Setup(studio_config(st)->options.integerScale);
			in->Poll(video->scale);
			studio_tick(st, in->Frame(studio_mem(st)->ram->input.mouse.relative));
			if (!in->chars.empty()) in->chars.pop_front();
			const tic_mem* m = studio_mem(st);
			studio_sound(st);
			audio->Play(m->product.samples.buffer, m->product.samples.count);
			video->Present(m->product.screen);

			// 60 quadros por segundo; a fila de som (alvo de 60 ms) ajusta o passo em ate 1%,
			// porque o relogio do som nao e identico ao do sistema
			int64_t step = FRAME;
			if (audio->rate) {
				int64_t queued = msxpi_audio_queued(), target = audio->rate * 6 / 100;
				if (queued) step += std::clamp((queued - target) * FRAME / 100 / target, -FRAME / 100, FRAME / 100);
				else step -= FRAME / 100;
			}
			due += step;
			int64_t now = int64_t(msxpi_time_ns());
			if (now - due > 4 * FRAME) due = now; // atrasou demais: nao tenta alcancar
			while ((now = int64_t(msxpi_time_ns())) < due)
				msxpi_delay_us(uint32_t(std::clamp<int64_t>((due - now) / 1000, 1, 2000)));
		}
	}
	k->StopWatchdog();
	k->BootStepsDone();
	if (s_Studio) {
		Studio* st = s_Studio;
		s_Studio = nullptr;
		if (!setjmp(g_Quit)) studio_delete(st);
	}
	audio->Close();
	g_In = nullptr;
	http_log_enable(true);
	msxpi_input_flush();
	sdcache_flush();
}
