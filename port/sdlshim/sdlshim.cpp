// MSXPi SDL3 shim - implementacao. Veja port/include/SDL3/SDL.h
#include <SDL3/SDL.h>

#include "msxpi_platform.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <deque>
#include <string>

// ------------------------------------------------------------ geral / tempo

static std::string lastError;

extern "C" bool SDL_Init(Uint32) { return true; }
extern "C" bool SDL_InitSubSystem(Uint32) { return true; }
extern "C" void SDL_QuitSubSystem(Uint32) {}
extern "C" Uint32 SDL_WasInit(Uint32 flags) { return flags; }
extern "C" void SDL_Quit() {}
extern "C" const char* SDL_GetError() { return lastError.c_str(); }
extern "C" bool SDL_SetHint(const char*, const char*) { return true; }
extern "C" void SDL_free(void* p) { free(p); }

extern "C" Uint64 SDL_GetTicksNS() { return msxpi_time_ns(); }
extern "C" Uint64 SDL_GetTicks() { return msxpi_time_ns() / 1000000u; }
extern "C" void SDL_Delay(Uint32 ms) { msxpi_delay_us(ms * 1000u); }
extern "C" void SDL_DelayNS(Uint64 ns) { msxpi_delay_us(Uint32(ns / 1000u)); }

extern "C" SDL_PropertiesID SDL_CreateProperties() { return 1; }
extern "C" void SDL_DestroyProperties(SDL_PropertiesID) {}
extern "C" bool SDL_SetNumberProperty(SDL_PropertiesID, const char*, Sint64) { return true; }
extern "C" bool SDL_SetStringProperty(SDL_PropertiesID, const char*, const char*) { return true; }
extern "C" void* SDL_GetPointerProperty(SDL_PropertiesID, const char*, void* def) { return def; }

// --------------------------------------------------------------- teclado

namespace {

struct KeyChars { char normal, shifted; };

// layout US (indice = scancode HID)
KeyChars usChar(int sc)
{
	if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) {
		char c = char('a' + (sc - SDL_SCANCODE_A));
		return {c, char(c - 32)};
	}
	switch (sc) {
	case SDL_SCANCODE_1: return {'1', '!'};
	case SDL_SCANCODE_2: return {'2', '@'};
	case SDL_SCANCODE_3: return {'3', '#'};
	case SDL_SCANCODE_4: return {'4', '$'};
	case SDL_SCANCODE_5: return {'5', '%'};
	case SDL_SCANCODE_6: return {'6', '^'};
	case SDL_SCANCODE_7: return {'7', '&'};
	case SDL_SCANCODE_8: return {'8', '*'};
	case SDL_SCANCODE_9: return {'9', '('};
	case SDL_SCANCODE_0: return {'0', ')'};
	case SDL_SCANCODE_SPACE: return {' ', ' '};
	case SDL_SCANCODE_MINUS: return {'-', '_'};
	case SDL_SCANCODE_EQUALS: return {'=', '+'};
	case SDL_SCANCODE_LEFTBRACKET: return {'[', '{'};
	case SDL_SCANCODE_RIGHTBRACKET: return {']', '}'};
	case SDL_SCANCODE_BACKSLASH: return {'\\', '|'};
	case SDL_SCANCODE_NONUSHASH: return {'#', '~'};
	case SDL_SCANCODE_SEMICOLON: return {';', ':'};
	case SDL_SCANCODE_APOSTROPHE: return {'\'', '"'};
	case SDL_SCANCODE_GRAVE: return {'`', '~'};
	case SDL_SCANCODE_COMMA: return {',', '<'};
	case SDL_SCANCODE_PERIOD: return {'.', '>'};
	case SDL_SCANCODE_SLASH: return {'/', '?'};
	case SDL_SCANCODE_NONUSBACKSLASH: return {'\\', '|'};
	case SDL_SCANCODE_KP_DIVIDE: return {'/', '/'};
	case SDL_SCANCODE_KP_MULTIPLY: return {'*', '*'};
	case SDL_SCANCODE_KP_MINUS: return {'-', '-'};
	case SDL_SCANCODE_KP_PLUS: return {'+', '+'};
	case SDL_SCANCODE_KP_PERIOD: return {'.', '.'};
	case SDL_SCANCODE_KP_COMMA: return {',', ','};
	default:
		if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) { char c = char('1' + sc - SDL_SCANCODE_KP_1); return {c, c}; }
		if (sc == SDL_SCANCODE_KP_0) return {'0', '0'};
		return {0, 0};
	}
}

// layout ABNT2 (Brasil): difere do US nas teclas abaixo. Ç vira 'c' com cedilha
// (U+00E7) via 'utf8Cedilla'; acentos mortos produzem o proprio caractere.
KeyChars abnt2Char(int sc, bool& cedilla)
{
	cedilla = false;
	switch (sc) {
	case SDL_SCANCODE_6: return {'6', '^'}; // '¨' no ABNT2; usamos '^' (existe no MSX)
	case SDL_SCANCODE_GRAVE: return {'\'', '"'};
	case SDL_SCANCODE_LEFTBRACKET: return {'\'', '`'}; // acento agudo/crase (mortos)
	case SDL_SCANCODE_RIGHTBRACKET: return {'[', '{'};
	case SDL_SCANCODE_NONUSHASH: return {']', '}'};
	case SDL_SCANCODE_BACKSLASH: return {']', '}'};
	case SDL_SCANCODE_SEMICOLON: cedilla = true; return {0, 0};
	case SDL_SCANCODE_APOSTROPHE: return {'~', '^'};
	case SDL_SCANCODE_SLASH: return {';', ':'};
	case SDL_SCANCODE_NONUSBACKSLASH: return {'\\', '|'};
	case SDL_SCANCODE_INTERNATIONAL1: return {'/', '?'};
	default: return usChar(sc);
	}
}

SDL_Keymod modState = SDL_KMOD_NONE;
bool capsLock = false;

SDL_Keymod modForScancode(int sc)
{
	switch (sc) {
	case SDL_SCANCODE_LCTRL: return SDL_KMOD_LCTRL;
	case SDL_SCANCODE_RCTRL: return SDL_KMOD_RCTRL;
	case SDL_SCANCODE_LSHIFT: return SDL_KMOD_LSHIFT;
	case SDL_SCANCODE_RSHIFT: return SDL_KMOD_RSHIFT;
	case SDL_SCANCODE_LALT: return SDL_KMOD_LALT;
	case SDL_SCANCODE_RALT: return SDL_KMOD_RALT;
	case SDL_SCANCODE_LGUI: return SDL_KMOD_LGUI;
	case SDL_SCANCODE_RGUI: return SDL_KMOD_RGUI;
	default: return SDL_KMOD_NONE;
	}
}

std::deque<SDL_Event> queue;     // eventos ja traduzidos (somente core do emulador)
char textBuf[8][8];              // armazenamento dos textos (SDL_TextInputEvent.text)
unsigned textIdx = 0;
float mouseX = 0, mouseY = 0;
SDL_MouseButtonFlags mouseButtons = 0;

void pushText(const char* utf8)
{
	char* slot = textBuf[textIdx++ % 8];
	strncpy(slot, utf8, 7); slot[7] = 0;
	SDL_Event e{};
	e.text.type = SDL_EVENT_TEXT_INPUT;
	e.text.timestamp = msxpi_time_ns();
	e.text.windowID = 1;
	e.text.text = slot;
	queue.push_back(e);
}

void translateKey(const msxpi_input_event& in)
{
	auto sc = SDL_Scancode(in.scancode);
	if (in.down && in.scancode == msxpi_menu_scancode()) {
		msxpi_request_menu();
		return;
	}
	if (in.scancode == 0x43) { // F10: console Tcl
		if (in.down) msxpi_request_console();
		return;
	}
	if (auto m = modForScancode(sc)) {
		modState = in.down ? SDL_Keymod(modState | m) : SDL_Keymod(modState & ~m);
	}
	if (sc == SDL_SCANCODE_CAPSLOCK && in.down) {
		capsLock = !capsLock;
		modState = capsLock ? SDL_Keymod(modState | SDL_KMOD_CAPS) : SDL_Keymod(modState & ~SDL_KMOD_CAPS);
	}

	SDL_Event e{};
	e.key.type = in.down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
	e.key.timestamp = msxpi_time_ns();
	e.key.windowID = 1;
	e.key.which = 1;
	e.key.scancode = sc;
	e.key.key = SDL_GetKeyFromScancode(sc, modState, true);
	e.key.mod = modState;
	e.key.raw = Uint16(in.scancode);
	e.key.down = in.down != 0;
	e.key.repeat = false;
	queue.push_back(e);

	// texto (modo CHARACTER do teclado do openMSX)
	if (in.down && !(modState & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) {
		bool shift = (modState & SDL_KMOD_SHIFT) != 0;
		bool cedilla = false;
		KeyChars kc = msxpi_keyboard_layout() == 1 ? abnt2Char(sc, cedilla) : usChar(sc);
		if (cedilla) {
			pushText((shift != capsLock) ? "\xC3\x87" : "\xC3\xA7"); // Ç ç
		} else if (kc.normal) {
			char c = shift ? kc.shifted : kc.normal;
			if (capsLock && c >= 'a' && c <= 'z') c = char(c - 32);
			else if (capsLock && shift && c >= 'A' && c <= 'Z') c = char(c + 32);
			char s[2] = {c, 0};
			pushText(s);
		}
	}
}

void translateMouse(const msxpi_input_event& in)
{
	if (in.dx || in.dy) {
		mouseX += float(in.dx); mouseY += float(in.dy);
		SDL_Event e{};
		e.motion.type = SDL_EVENT_MOUSE_MOTION;
		e.motion.timestamp = msxpi_time_ns();
		e.motion.windowID = 1;
		e.motion.xrel = float(in.dx); e.motion.yrel = float(in.dy);
		e.motion.x = mouseX; e.motion.y = mouseY;
		queue.push_back(e);
	}
	static const struct { int bit; Uint8 button; } map[] = {
		{1, SDL_BUTTON_LEFT}, {2, SDL_BUTTON_RIGHT}, {4, SDL_BUTTON_MIDDLE}};
	for (auto& m : map) {
		bool now = (in.buttons & m.bit) != 0;
		bool before = (mouseButtons & SDL_BUTTON_MASK(m.button)) != 0;
		if (now == before) continue;
		mouseButtons ^= SDL_BUTTON_MASK(m.button);
		SDL_Event e{};
		e.button.type = now ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
		e.button.timestamp = msxpi_time_ns();
		e.button.windowID = 1;
		e.button.button = m.button;
		e.button.down = now;
		e.button.clicks = 1;
		e.button.x = mouseX; e.button.y = mouseY;
		queue.push_back(e);
	}
	if (in.wheel) {
		SDL_Event e{};
		e.wheel.type = SDL_EVENT_MOUSE_WHEEL;
		e.wheel.timestamp = msxpi_time_ns();
		e.wheel.windowID = 1;
		e.wheel.y = float(in.wheel);
		e.wheel.integer_y = in.wheel;
		e.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
		queue.push_back(e);
	}
}

void pumpEvents()
{
	msxpi_platform_poll();
	msxpi_input_event in;
	while (msxpi_input_next(&in)) {
		if (in.type == MSXPI_IN_KEY) translateKey(in);
		else if (in.type == MSXPI_IN_MOUSE) translateMouse(in);
	}
}

} // namespace

extern "C" SDL_Keycode SDL_GetKeyFromScancode(SDL_Scancode sc, SDL_Keymod, bool)
{
	if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return SDL_Keycode('a' + (sc - SDL_SCANCODE_A));
	if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return SDL_Keycode('1' + (sc - SDL_SCANCODE_1));
	switch (sc) {
	case SDL_SCANCODE_0: return SDLK_0;
	case SDL_SCANCODE_RETURN: return SDLK_RETURN;
	case SDL_SCANCODE_ESCAPE: return SDLK_ESCAPE;
	case SDL_SCANCODE_BACKSPACE: return SDLK_BACKSPACE;
	case SDL_SCANCODE_TAB: return SDLK_TAB;
	case SDL_SCANCODE_SPACE: return SDLK_SPACE;
	case SDL_SCANCODE_DELETE: return SDLK_DELETE;
	case SDL_SCANCODE_UNKNOWN: return SDLK_UNKNOWN;
	default: break;
	}
	KeyChars kc = usChar(sc);
	if (kc.normal && !(sc >= SDL_SCANCODE_KP_DIVIDE && sc <= SDL_SCANCODE_KP_PERIOD) && sc != SDL_SCANCODE_KP_COMMA) {
		return SDL_Keycode((unsigned char)kc.normal);
	}
	return SDL_SCANCODE_TO_KEYCODE(sc);
}

extern "C" SDL_Scancode SDL_GetScancodeFromKey(SDL_Keycode key, SDL_Keymod* mod)
{
	if (mod) *mod = SDL_KMOD_NONE;
	if (key & SDLK_SCANCODE_MASK) return SDL_Scancode(key & ~SDLK_SCANCODE_MASK);
	for (int sc = 0; sc < 256; ++sc) {
		if (SDL_GetKeyFromScancode(SDL_Scancode(sc), SDL_KMOD_NONE, false) == key) return SDL_Scancode(sc);
	}
	return SDL_SCANCODE_UNKNOWN;
}

// nomes de teclas: usados pelos comandos 'bind' do openMSX
namespace {
struct KeyName { SDL_Keycode key; const char* name; };
const KeyName keyNames[] = {
	{SDLK_RETURN, "Return"}, {SDLK_ESCAPE, "Escape"}, {SDLK_BACKSPACE, "Backspace"},
	{SDLK_TAB, "Tab"}, {SDLK_SPACE, "Space"}, {SDLK_DELETE, "Delete"},
	{SDLK_CAPSLOCK, "CapsLock"}, {SDLK_PRINTSCREEN, "PrintScreen"}, {SDLK_SCROLLLOCK, "ScrollLock"},
	{SDLK_PAUSE, "Pause"}, {SDLK_INSERT, "Insert"}, {SDLK_HOME, "Home"}, {SDLK_PAGEUP, "PageUp"},
	{SDLK_END, "End"}, {SDLK_PAGEDOWN, "PageDown"}, {SDLK_RIGHT, "Right"}, {SDLK_LEFT, "Left"},
	{SDLK_DOWN, "Down"}, {SDLK_UP, "Up"},
	{SDLK_F1, "F1"}, {SDLK_F2, "F2"}, {SDLK_F3, "F3"}, {SDLK_F4, "F4"}, {SDLK_F5, "F5"},
	{SDLK_F6, "F6"}, {SDLK_F7, "F7"}, {SDLK_F8, "F8"}, {SDLK_F9, "F9"}, {SDLK_F10, "F10"},
	{SDLK_F11, "F11"}, {SDLK_F12, "F12"},
	{SDLK_LCTRL, "Left Ctrl"}, {SDLK_RCTRL, "Right Ctrl"}, {SDLK_LSHIFT, "Left Shift"},
	{SDLK_RSHIFT, "Right Shift"}, {SDLK_LALT, "Left Alt"}, {SDLK_RALT, "Right Alt"},
	{SDLK_LGUI, "Left GUI"}, {SDLK_RGUI, "Right GUI"}, {SDLK_MENU, "Menu"},
	{SDLK_KP_ENTER, "Keypad Enter"}, {SDLK_KP_PLUS, "Keypad +"}, {SDLK_KP_MINUS, "Keypad -"},
	{SDLK_KP_MULTIPLY, "Keypad *"}, {SDLK_KP_DIVIDE, "Keypad /"}, {SDLK_KP_PERIOD, "Keypad ."},
	{SDLK_KP_0, "Keypad 0"}, {SDLK_KP_1, "Keypad 1"}, {SDLK_KP_2, "Keypad 2"}, {SDLK_KP_3, "Keypad 3"},
	{SDLK_KP_4, "Keypad 4"}, {SDLK_KP_5, "Keypad 5"}, {SDLK_KP_6, "Keypad 6"}, {SDLK_KP_7, "Keypad 7"},
	{SDLK_KP_8, "Keypad 8"}, {SDLK_KP_9, "Keypad 9"},
};
}

extern "C" const char* SDL_GetKeyName(SDL_Keycode key)
{
	for (auto& k : keyNames) if (k.key == key) return k.name;
	static char buf[8][4]; static unsigned i = 0;
	if (key >= 0x20 && key < 0x7f) {
		char* b = buf[i++ % 8];
		b[0] = char((key >= 'a' && key <= 'z') ? key - 32 : key); b[1] = 0;
		return b;
	}
	return "";
}

extern "C" SDL_Keycode SDL_GetKeyFromName(const char* name)
{
	if (!name || !*name) return SDLK_UNKNOWN;
	for (auto& k : keyNames) if (strcasecmp(k.name, name) == 0) return k.key;
	if (!name[1]) {
		char c = name[0];
		if (c >= 'A' && c <= 'Z') c = char(c + 32);
		return SDL_Keycode((unsigned char)c);
	}
	return SDLK_UNKNOWN;
}

extern "C" const char* SDL_GetScancodeName(SDL_Scancode sc)
{
	return SDL_GetKeyName(SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false));
}
extern "C" SDL_Scancode SDL_GetScancodeFromName(const char* name)
{
	return SDL_GetScancodeFromKey(SDL_GetKeyFromName(name), nullptr);
}
extern "C" SDL_Keymod SDL_GetModState() { return modState; }
extern "C" bool SDL_StartTextInput(SDL_Window*) { return true; }
extern "C" bool SDL_TextInputActive(SDL_Window*) { return true; }

// ---------------------------------------------------------------- eventos

extern "C" bool SDL_PollEvent(SDL_Event* event)
{
	if (queue.empty()) pumpEvents();
	if (queue.empty()) return false;
	if (event) {
		*event = queue.front();
		queue.pop_front();
	}
	return true;
}

extern "C" bool SDL_WaitEventTimeout(SDL_Event* event, Sint32 timeoutMS)
{
	Uint64 deadline = msxpi_time_ns() + Uint64(timeoutMS < 0 ? 0 : timeoutMS) * 1000000u;
	while (true) {
		if (SDL_PollEvent(event)) return true;
		if (timeoutMS >= 0 && msxpi_time_ns() >= deadline) return false;
		msxpi_yield();
	}
}

extern "C" bool SDL_WaitEvent(SDL_Event* event) { return SDL_WaitEventTimeout(event, -1); }

extern "C" bool SDL_PushEvent(SDL_Event* event)
{
	queue.push_back(*event);
	return true;
}

// ------------------------------------------------------------------ mouse

extern "C" void SDL_DestroyCursor(SDL_Cursor*) {}
extern "C" SDL_MouseButtonFlags SDL_GetMouseState(float* x, float* y)
{
	if (x) *x = mouseX;
	if (y) *y = mouseY;
	return mouseButtons;
}
extern "C" SDL_Window* SDL_GetMouseFocus() { return nullptr; }
extern "C" void SDL_WarpMouseInWindow(SDL_Window*, float x, float y) { mouseX = x; mouseY = y; }

// --------------------------------------------------------------- joystick
// (joysticks USB ainda nao suportados: nenhum dispositivo e anunciado)
extern "C" SDL_Joystick* SDL_OpenJoystick(SDL_JoystickID) { return nullptr; }
extern "C" void SDL_CloseJoystick(SDL_Joystick*) {}
extern "C" SDL_JoystickID SDL_GetJoystickID(SDL_Joystick*) { return 0; }
extern "C" const char* SDL_GetJoystickName(SDL_Joystick*) { return ""; }
extern "C" Sint16 SDL_GetJoystickAxis(SDL_Joystick*, int) { return 0; }
extern "C" int SDL_GetNumJoystickAxes(SDL_Joystick*) { return 0; }
extern "C" int SDL_GetNumJoystickBalls(SDL_Joystick*) { return 0; }
extern "C" int SDL_GetNumJoystickButtons(SDL_Joystick*) { return 0; }
extern "C" int SDL_GetNumJoystickHats(SDL_Joystick*) { return 0; }
extern "C" void SDL_SetJoystickEventsEnabled(bool) {}

// ------------------------------------------------------------------ audio

struct SDL_AudioStream {
	SDL_AudioSpec spec;
	SDL_AudioStreamCallback callback;
	void* userdata;
};

extern "C" SDL_AudioStream* SDL_OpenAudioDeviceStream(SDL_AudioDeviceID, const SDL_AudioSpec* spec,
                                                      SDL_AudioStreamCallback cb, void* userdata)
{
	int wanted = spec ? spec->freq : 44100;
	int freq = msxpi_audio_open(wanted, 2048);
	if (!freq) { lastError = "no sound device"; return nullptr; }
	auto* s = new SDL_AudioStream{};
	s->spec = {SDL_AUDIO_F32, 2, freq};
	s->callback = cb;
	s->userdata = userdata;
	return s;
}
extern "C" bool SDL_GetAudioStreamFormat(SDL_AudioStream* s, SDL_AudioSpec* src, SDL_AudioSpec* dst)
{
	if (src) *src = s->spec;
	if (dst) *dst = s->spec;
	return true;
}
extern "C" bool SDL_SetAudioStreamFormat(SDL_AudioStream* s, const SDL_AudioSpec* src, const SDL_AudioSpec*)
{
	// o dispositivo ja foi aberto na frequencia real; so aceitamos a mesma
	if (src && src->freq != s->spec.freq) { lastError = "sample rate change not supported"; return false; }
	return true;
}
extern "C" bool SDL_PutAudioStreamData(SDL_AudioStream*, const void* buf, int len)
{
	msxpi_audio_write(static_cast<const float*>(buf), len / int(2 * sizeof(float)));
	return true;
}
extern "C" int SDL_GetAudioStreamQueued(SDL_AudioStream*)
{
	return msxpi_audio_queued() * int(2 * sizeof(float));
}
extern "C" bool SDL_ClearAudioStream(SDL_AudioStream*) { msxpi_audio_clear(); return true; }
extern "C" bool SDL_PauseAudioStreamDevice(SDL_AudioStream*) { msxpi_audio_pause(1); return true; }
extern "C" bool SDL_ResumeAudioStreamDevice(SDL_AudioStream*) { msxpi_audio_pause(0); return true; }
extern "C" void SDL_DestroyAudioStream(SDL_AudioStream* s) { msxpi_audio_close(); delete s; }
extern "C" bool SDL_LoadWAV(const char*, SDL_AudioSpec*, Uint8**, Uint32*)
{
	lastError = "SDL_LoadWAV not supported";
	return false;
}

// ------------------------------------------------------------ superficies

extern "C" SDL_Surface* SDL_CreateSurfaceFrom(int w, int h, SDL_PixelFormat format, void* pixels, int pitch)
{
	auto* s = new SDL_Surface{};
	s->w = w; s->h = h; s->format = format; s->pixels = pixels; s->pitch = pitch; s->refcount = 1;
	return s;
}
extern "C" SDL_Surface* SDL_CreateSurface(int w, int h, SDL_PixelFormat format)
{
	int bpp = format == SDL_PIXELFORMAT_RGB565 ? 2 : 4;
	auto* s = SDL_CreateSurfaceFrom(w, h, format, calloc(size_t(w) * h, bpp), w * bpp);
	s->flags = 1; // dono dos pixels
	return s;
}
extern "C" void SDL_DestroySurface(SDL_Surface* s)
{
	if (!s) return;
	if (s->flags & 1) free(s->pixels);
	delete s;
}
extern "C" SDL_PixelFormat SDL_GetPixelFormatForMasks(int bpp, Uint32 R, Uint32, Uint32, Uint32)
{
	if (bpp == 16) return SDL_PIXELFORMAT_RGB565;
	return R == 0x000000FF ? SDL_PIXELFORMAT_ABGR8888 : SDL_PIXELFORMAT_ARGB8888;
}
extern "C" bool SDL_SetSurfaceColorKey(SDL_Surface*, bool, Uint32) { return true; }

// ---------------------------------------------------- janela (sem janela)

extern "C" SDL_WindowID SDL_GetWindowID(SDL_Window*) { return 1; }
extern "C" SDL_Window* SDL_GetWindowFromID(SDL_WindowID) { return nullptr; }
extern "C" SDL_WindowFlags SDL_GetWindowFlags(SDL_Window*) { return SDL_WINDOW_FULLSCREEN; }
extern "C" bool SDL_GetWindowSize(SDL_Window*, int* w, int* h) { if (w) *w = 480; if (h) *h = 320; return true; }
extern "C" bool SDL_GetWindowSizeInPixels(SDL_Window* win, int* w, int* h) { return SDL_GetWindowSize(win, w, h); }
extern "C" bool SDL_GetWindowPosition(SDL_Window*, int* x, int* y) { if (x) *x = 0; if (y) *y = 0; return true; }
extern "C" bool SDL_SetWindowTitle(SDL_Window*, const char*) { return true; }
extern "C" bool SDL_GetWindowMouseGrab(SDL_Window*) { return true; }
extern "C" bool SDL_SetWindowMouseGrab(SDL_Window*, bool) { return true; }
extern "C" void SDL_DestroyWindow(SDL_Window*) {}
extern "C" void SDL_DestroyRenderer(SDL_Renderer*) {}
extern "C" void SDL_DestroyTexture(SDL_Texture*) {}
extern "C" SDL_Window* SDL_GL_GetCurrentWindow() { return nullptr; }


// Caractere ASCII de uma tecla (console Tcl do MSXPi); 0 se nao houver.
extern "C" int msxpi_key_char(int scancode, int shift, int caps)
{
	bool cedilla = false;
	KeyChars kc = msxpi_keyboard_layout() == 1 ? abnt2Char(scancode, cedilla) : usChar(scancode);
	if (cedilla) return (shift != caps) ? 'C' : 'c';
	if (!kc.normal) return 0;
	char c = shift ? kc.shifted : kc.normal;
	if (caps && c >= 'a' && c <= 'z') c = char(c - 32);
	else if (caps && shift && c >= 'A' && c <= 'Z') c = char(c + 32);
	return (unsigned char)c;
}
