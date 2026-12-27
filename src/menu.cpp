// MSXPi - menu LVGL (480x320). Navegacao: setas, Enter, Esc (voltar), letras (busca),
// PgUp/PgDn; mouse opcional. Fontes do LVGL so tem ASCII: textos sem acentos.
#include "menu.h"
std::string msxpi_audio_test(); // platform.cpp
#include "config.h"
#include "input.h"
#include "kernel.h"
#include "overlay.h"
#include "acervo.h"
#include "editor.h"
#include "network.h"

#include <lvgl/lvgl/lvgl.h>
#include <fatfs/ff.h>

#include <algorithm>
#include <cstdio>
#include <unistd.h>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace {

// ------------------------------------------------------------ porte LVGL

bool               s_LvInit = false;
lv_display_t*      s_Display = nullptr;
lv_indev_t*        s_Keypad = nullptr;
lv_indev_t*        s_Pointer = nullptr;
lv_obj_t*          s_Cursor = nullptr;
std::deque<uint32_t> s_Keys;
int                s_PtrX = 240, s_PtrY = 160;
bool               s_PtrPressed = false;
bool               s_MouseSeen = false;
bool               s_Shift = false;
std::vector<int>   s_Typed; // letras digitadas (busca na lista)

uint32_t tickCb() { return uint32_t(msxpi_time_ns() / 1000000u); }

void flushCb(lv_display_t* disp, const lv_area_t* area, uint8_t* px)
{
	CBcmFrameBuffer* fb = CKernel::Get()->FrameBuffer();
	auto* base = reinterpret_cast<uint8_t*>(uintptr_t(fb->GetBuffer()));
	unsigned pitch = fb->GetPitch();
	int w = area->x2 - area->x1 + 1;
	auto* src = reinterpret_cast<const uint16_t*>(px);
	for (int y = area->y1; y <= area->y2; ++y) {
		memcpy(base + y * pitch + area->x1 * 2, src, size_t(w) * 2);
		src += w;
	}
	lv_display_flush_ready(disp);
}

uint32_t lvKeyFromScancode(int sc)
{
	switch (sc) {
	// No LVGL o foco entre os itens de um grupo anda com NEXT/PREV; UP/DOWN
	// iriam para o botao focado, que os ignora. O menu so tem botoes de lista.
	case 0x52: case 0x50: return LV_KEY_PREV;   // seta acima / esquerda
	case 0x51: case 0x4F: return LV_KEY_NEXT;   // seta abaixo / direita
	case 0x28: case 0x58: return LV_KEY_ENTER;
	case 0x29: case 0x2A: return LV_KEY_ESC;   // Esc / Backspace = voltar
	case 0x2B: return s_Shift ? LV_KEY_PREV : LV_KEY_NEXT;
	case 0x4A: return LV_KEY_HOME;
	case 0x4D: return LV_KEY_END;
	default: return 0;
	}
}

void pumpInput()
{
	CKernel::Get()->PollDevices();
	msxpi_input_event ev;
	while (msxpi_input_next(&ev)) {
		if (ev.type == MSXPI_IN_KEY) {
			if (ev.scancode == 0xE1 || ev.scancode == 0xE5) s_Shift = ev.down;
			if (!ev.down) continue;
			if (ev.scancode == msxpi_menu_scancode()) { s_Keys.push_back(LV_KEY_ESC); continue; }
			if (ev.scancode == 0x4B) { for (int i = 0; i < 8; ++i) s_Keys.push_back(LV_KEY_PREV); continue; } // PgUp
			if (ev.scancode == 0x4E) { for (int i = 0; i < 8; ++i) s_Keys.push_back(LV_KEY_NEXT); continue; } // PgDn
			if (uint32_t k = lvKeyFromScancode(ev.scancode)) { s_Keys.push_back(k); continue; }
			if (ev.scancode >= 0x04 && ev.scancode <= 0x1D) s_Typed.push_back('a' + ev.scancode - 0x04);
			else if (ev.scancode >= 0x1E && ev.scancode <= 0x26) s_Typed.push_back('1' + ev.scancode - 0x1E);
			else if (ev.scancode == 0x27) s_Typed.push_back('0');
		} else if (ev.type == MSXPI_IN_MOUSE) {
			s_MouseSeen = true;
			int W = lv_display_get_horizontal_resolution(s_Display);
			int H = lv_display_get_vertical_resolution(s_Display);
			s_PtrX = std::clamp(s_PtrX + ev.dx, 0, W - 1);
			s_PtrY = std::clamp(s_PtrY + ev.dy, 0, H - 1);
			s_PtrPressed = (ev.buttons & 1) != 0;
			if (ev.wheel) {
				for (int i = 0; i < std::abs(ev.wheel) * 3; ++i)
					s_Keys.push_back(ev.wheel < 0 ? LV_KEY_NEXT : LV_KEY_PREV);
			}
			if (ev.buttons & 2) s_Keys.push_back(LV_KEY_ESC); // botao direito = voltar
		}
	}
}

uint32_t s_LastKey = 0;
void keypadRead(lv_indev_t*, lv_indev_data_t* data)
{
	// cada tecla gera um ciclo pressionado -> solto
	static bool pressed = false;
	if (pressed) {
		pressed = false;
		data->key = s_LastKey;
		data->state = LV_INDEV_STATE_RELEASED;
		data->continue_reading = !s_Keys.empty();
		return;
	}
	if (s_Keys.empty()) {
		data->key = s_LastKey;
		data->state = LV_INDEV_STATE_RELEASED;
		return;
	}
	s_LastKey = s_Keys.front();
	s_Keys.pop_front();
	pressed = true;
	data->key = s_LastKey;
	data->state = LV_INDEV_STATE_PRESSED;
	data->continue_reading = true;
}

void pointerRead(lv_indev_t*, lv_indev_data_t* data)
{
	data->point.x = s_PtrX;
	data->point.y = s_PtrY;
	data->state = s_PtrPressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

void lvglInit()
{
	if (s_LvInit) return;
	s_LvInit = true;
	lv_init();
	lv_tick_set_cb(tickCb);
	CBcmFrameBuffer* fb = CKernel::Get()->FrameBuffer();
	int W = int(fb->GetWidth()), H = int(fb->GetHeight());
	s_Display = lv_display_create(W, H);
	lv_display_set_color_format(s_Display, LV_COLOR_FORMAT_RGB565);
	size_t bufBytes = size_t(W) * 40 * 2;
	void* buf1 = aligned_alloc(64, bufBytes);
	void* buf2 = aligned_alloc(64, bufBytes);
	lv_display_set_buffers(s_Display, buf1, buf2, uint32_t(bufBytes), LV_DISPLAY_RENDER_MODE_PARTIAL);
	lv_display_set_flush_cb(s_Display, flushCb);

	s_Keypad = lv_indev_create();
	lv_indev_set_type(s_Keypad, LV_INDEV_TYPE_KEYPAD);
	lv_indev_set_read_cb(s_Keypad, keypadRead);

	s_Pointer = lv_indev_create();
	lv_indev_set_type(s_Pointer, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(s_Pointer, pointerRead);
	s_Cursor = lv_obj_create(lv_layer_sys());
	lv_obj_remove_style_all(s_Cursor);
	lv_obj_set_size(s_Cursor, 8, 8);
	lv_obj_set_style_radius(s_Cursor, 4, 0);
	lv_obj_set_style_bg_opa(s_Cursor, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(s_Cursor, lv_color_hex(0xFFD000), 0);
	lv_obj_set_style_border_width(s_Cursor, 1, 0);
	lv_obj_set_style_border_color(s_Cursor, lv_color_black(), 0);
	lv_indev_set_cursor(s_Pointer, s_Cursor);
}

// --------------------------------------------------------------- paginas

struct Item {
	std::string text;
	std::function<void()> action;
	bool header = false;
};

struct Page {
	std::string title;
	std::function<std::vector<Item>()> build; // reconstruida a cada exibicao
	int focus = 0;
};

class Menu
{
public:
	Menu(MenuHost& h, const std::string& msg) : host(h), message(msg) {}
	MenuResult Run();

private:
	void Push(Page p) { pages.push_back(std::move(p)); dirty = true; }
	void Pop() { if (pages.size() > 1) { pages.pop_back(); dirty = true; } else done = true; }
	void Show();
	void SetStatus(const std::string& s, bool error);
	void Exec(const std::string& cmd, const std::string& okMsg);
	void HandleTyped();

	Page RootPage();
	Page MachinePage();
	Page ExtensionPage();
	Page FilePage(const std::string& title, std::string dir, std::vector<std::string> exts,
	              std::function<void(const std::string&)> onPick, std::function<void()> onEject);
	Page OptionsPage();
	Page NewHDPage();
	Page StatePage(bool save);
	void UseHD(const std::string& path);

	void PickMedia(const char* what, std::string MSXPiConfig::* field, const char* cmd,
	               const char* startDir, std::vector<std::string> exts, bool powerCycle = false);

private:
	MenuHost& host;
	std::string message;
	std::vector<Page> pages;
	std::vector<lv_obj_t*> buttons;
	std::vector<std::string> buttonTexts;
	lv_obj_t* screen = nullptr;
	lv_obj_t* list = nullptr;
	lv_obj_t* status = nullptr;
	lv_group_t* group = nullptr;
	bool dirty = true;
	bool done = false;
	MenuResult result = MenuResult::Continue;
	std::vector<Item> items;
	std::string statusText;
	bool statusError = false;
};

void itemClicked(lv_event_t* e)
{
	auto* fn = static_cast<std::function<void()>*>(lv_event_get_user_data(e));
	if (fn && *fn) (*fn)();
}

void Menu::SetStatus(const std::string& s, bool error)
{
	statusText = s;
	statusError = error;
	if (status) {
		lv_label_set_text(status, s.c_str());
		lv_obj_set_style_text_color(status, error ? lv_color_hex(0xFF6060) : lv_color_hex(0x80FF80), 0);
	}
}

void Menu::Exec(const std::string& cmd, const std::string& okMsg)
{
	if (!host.Running()) { SetStatus("Gravado na configuracao (vale apos reiniciar)", false); return; }
	// Comandos podem demorar (ex.: ext ide cria um HD de 100 MB): o rodape mostra
	// o comando, ha quanto tempo roda e o ultimo setor lido/gravado no cartao.
	static std::string stepText;
	stepText = "executando: " + cmd;
	if (stepText.size() > 56) stepText = stepText.substr(0, 53) + "...";
	CKernel::Get()->TraceStorage(true);
	CKernel::Get()->BootStep(stepText.c_str());
	auto err = host.Execute(cmd);
	CKernel::Get()->BootStepsDone();
	CKernel::Get()->TraceStorage(false);
	if (screen) lv_obj_invalidate(screen); // apaga o rodape de diagnostico
	if (err.empty()) SetStatus(okMsg, false);
	else SetStatus(err, true);
}

std::string baseName(const std::string& p)
{
	auto s = p.find_last_of('/');
	return s == std::string::npos ? p : p.substr(s + 1);
}

std::string lower(std::string s)
{
	for (auto& c : s) c = char(tolower((unsigned char)c));
	return s;
}

void Menu::PickMedia(const char* what, std::string MSXPiConfig::* field, const char* cmd,
                     const char* startDir, std::vector<std::string> exts, bool powerCycle)
{
	auto& cfg = host.Config();
	std::string dir = startDir;
	if (!(cfg.*field).empty()) {
		auto s = (cfg.*field).find_last_of('/');
		if (s != std::string::npos && s > 0) dir = (cfg.*field).substr(0, s);
	}
	std::string c = cmd;
	Push(FilePage(what, dir, std::move(exts),
		[this, field, c, powerCycle, what](const std::string& path) {
			host.Config().*field = path;
			std::string full = c + " " + TclQuote(path);
			if (powerCycle && host.Running()) {
				host.Execute("set power off");
				Exec(full, std::string(what) + ": " + baseName(path));
				host.Execute("set power on");
			} else {
				Exec(full, std::string(what) + ": " + baseName(path));
			}
			pages.pop_back(); dirty = true;
		},
		[this, field, c, what, powerCycle]() {
			host.Config().*field = "";
			if (powerCycle && host.Running()) host.Execute("set power off");
			Exec(c + " eject", std::string(what) + ": ejetado");
			if (powerCycle && host.Running()) host.Execute("set power on");
			pages.pop_back(); dirty = true;
		}));
}

// Cria uma imagem de HD vazia: ftruncate so aloca os clusters no FatFs (rapido);
// o inicio (MBR/tabela de particoes) e zerado para o Nextor ver um disco limpo.
static std::string CreateHDImage(const std::string& path, uint64_t bytes)
{
	FILE* f = fopen(path.c_str(), "wb+");
	if (!f) return "Nao foi possivel criar " + path;
	std::string err;
	if (ftruncate(fileno(f), off_t(bytes)) != 0) {
		err = "Sem espaco para o HD (" + std::to_string(bytes >> 20) + " MB)";
	} else {
		static const uint8_t zeros[4096] = {};
		fseek(f, 0, SEEK_SET);
		for (uint64_t pos = 0; pos < bytes && pos < 64 * 1024; pos += sizeof zeros) {
			if (fwrite(zeros, 1, sizeof zeros, f) != sizeof zeros) { err = "Erro ao gravar o HD"; break; }
		}
	}
	if (fclose(f) != 0 && err.empty()) err = "Erro ao fechar o HD";
	if (!err.empty()) remove(path.c_str());
	return err;
}

void Menu::UseHD(const std::string& path)
{
	if (!host.Running()) {
		host.Config().hda = path;
		SetStatus("HD criado: " + baseName(path) + " (vale apos reiniciar)", false);
		return;
	}
	host.Execute("set power off");
	std::string err = host.Execute("hda " + TclQuote(path));
	host.Execute("set power on");
	if (err.empty()) {
		host.Config().hda = path;
		SetStatus("HD criado e conectado: " + baseName(path), false);
	} else {
		// sem extensao IDE na maquina nao existe o comando hda
		SetStatus("HD criado em /msxpi/hd/" + baseName(path) +
		          ". Conecte uma extensao IDE e escolha-o em HD IDE/Nextor", true);
	}
}

Page Menu::NewHDPage()
{
	Page p;
	p.title = "Criar HD novo";
	p.build = [this]() {
		std::vector<Item> v;
		// espaco livre no cartao/pendrive atual
		DWORD freeClusters = 0;
		FATFS* fs = nullptr;
		uint64_t freeBytes = 0;
		if (f_getfree("", &freeClusters, &fs) == FR_OK && fs)
			freeBytes = uint64_t(freeClusters) * fs->csize * FF_MAX_SS;
		v.push_back({"Livre no cartao: " + std::to_string(freeBytes >> 20) + " MB", {}, true});
		v.push_back({"Depois, no MSX: CALL FDISK e Reset (Nextor)", {}, true});
		static const unsigned sizes[] = {32, 100, 256, 512, 1024, 2048, 4095}; // FAT32: < 4 GB por arquivo
		for (unsigned mb : sizes) {
			std::string text = mb >= 1024 ? std::to_string((mb + 1) / 1024) + " GB" : std::to_string(mb) + " MB";
			if (mb == 4095) text = "4 GB (4095 MB, maximo do FAT32)";
			v.push_back({text, [this, mb, freeBytes] {
				uint64_t bytes = uint64_t(mb) << 20;
				if (freeBytes && bytes + (16u << 20) > freeBytes) {
					SetStatus("Sem espaco livre para " + std::to_string(mb) + " MB", true);
					return;
				}
				f_mkdir(MSXPI_ROOT "/hd");
				std::string path;
				for (int n = 1; n < 1000; ++n) {
					path = std::string(MSXPI_ROOT "/hd/hd") + std::to_string(n) + "_" + std::to_string(mb) + "mb.dsk";
					FILINFO fi;
					if (f_stat(path.c_str(), &fi) != FR_OK) break;
				}
				SetStatus("Criando " + baseName(path) + "...", false);
				lv_refr_now(nullptr);
				std::string err = CreateHDImage(path, bytes);
				if (!err.empty()) { SetStatus(err, true); return; }
				UseHD(path);
				pages.pop_back(); dirty = true;
			}});
		}
		return v;
	};
	return p;
}

// Estados salvos: quicksave (Alt+F8 / Alt+F7) e slots 1..8 em MSXPI_SAVESTATES
Page Menu::StatePage(bool save)
{
	Page p;
	p.title = save ? "Salvar estado" : "Carregar estado";
	p.build = [this, save]() {
		std::vector<Item> v;
		v.push_back({"Atalhos: Alt+F8 salva e Alt+F7 carrega o rapido", {}, true});
		static const char* const names[] = {"quicksave", "slot1", "slot2", "slot3", "slot4",
		                                    "slot5", "slot6", "slot7", "slot8"};
		for (const char* n : names) {
			std::string path = std::string(MSXPI_SAVESTATES "/") + n + ".oms";
			FILINFO fi;
			bool exists = f_stat(path.c_str(), &fi) == FR_OK;
			std::string label = std::string(n) == "quicksave" ? "Rapido (quicksave)" : "Slot " + std::string(n + 4);
			label += exists ? "  [" + std::to_string((fi.fsize + 1023) / 1024) + " KB]" : "  (vazio)";
			if (!save && !exists) { v.push_back({label, [this] { SetStatus("Slot vazio", true); }}); continue; }
			std::string name = n;
			v.push_back({label, [this, save, name, exists] {
				SetStatus(save ? "Salvando " + name + "..." : "Carregando " + name + "...", false);
				lv_refr_now(nullptr);
				CKernel::Get()->TraceStorage(true);
				std::string err = host.Execute((save ? "savestate " : "loadstate ") + name);
				CKernel::Get()->TraceStorage(false);
				if (!err.empty()) { SetStatus(err, true); return; }
				if (save) { SetStatus("Estado salvo: " + name, false); dirty = true; }
				else done = true; // volta direto ao MSX carregado
				(void)exists;
			}});
		}
		return v;
	};
	return p;
}

Page Menu::RootPage()
{
	Page p;
	p.title = "MSXPi";
	p.build = [this]() {
		auto& cfg = host.Config();
		auto label = [](const char* l, const std::string& v) {
			return std::string(l) + ": " + (v.empty() ? std::string("(vazio)") : baseName(v));
		};
		std::vector<Item> v;
		if (host.Running()) v.push_back({"Voltar ao MSX", [this] { done = true; }});
		else v.push_back({"Salvar e reiniciar", [this] {
			host.Config().Save(MSXPI_INI); result = MenuResult::Reboot; done = true; }});
		v.push_back({"Maquina: " + host.CurrentMachine(), [this] { Push(MachinePage()); }});
		v.push_back({"Extensoes (IDE, Nextor, FM, SCC, V9990...)", [this] { Push(ExtensionPage()); }});
		v.push_back({label("Cartucho A", cfg.carta), [this] {
			PickMedia("Cartucho A", &MSXPiConfig::carta, "carta", MSXPI_ROOT "/roms",
			          {".rom", ".ri", ".mx1", ".mx2", ".col", ".sg", ".zip", ".gz"}); }});
		v.push_back({label("Cartucho B", cfg.cartb), [this] {
			PickMedia("Cartucho B", &MSXPiConfig::cartb, "cartb", MSXPI_ROOT "/roms",
			          {".rom", ".ri", ".mx1", ".mx2", ".col", ".sg", ".zip", ".gz"}); }});
		v.push_back({label("Disco A", cfg.diska), [this] {
			PickMedia("Disco A", &MSXPiConfig::diska, "diska", MSXPI_ROOT "/disks",
			          {".dsk", ".di1", ".di2", ".xsa", ".dmk", ".zip", ".gz"}); }});
		v.push_back({label("Disco B", cfg.diskb), [this] {
			PickMedia("Disco B", &MSXPiConfig::diskb, "diskb", MSXPI_ROOT "/disks",
			          {".dsk", ".di1", ".di2", ".xsa", ".dmk", ".zip", ".gz"}); }});
		v.push_back({label("HD IDE/Nextor", cfg.hda), [this] {
			PickMedia("HD", &MSXPiConfig::hda, "hda", MSXPI_ROOT "/hd",
			          {".dsk", ".img", ".hdd", ".vhd", ".ima"}, true); }});
		v.push_back({"Criar HD novo...", [this] { Push(NewHDPage()); }});
		v.push_back({label("Fita", cfg.cassette), [this] {
			PickMedia("Fita", &MSXPiConfig::cassette, "cassetteplayer", MSXPI_ROOT "/tapes",
			          {".cas", ".wav", ".tsx"}); }});
		if (host.Running()) {
			v.push_back({"Reset", [this] { Exec("reset", "Reset"); done = true; }});
			v.push_back({"Pausa liga/desliga", [this] { Exec("set pause [expr {![set pause]}]", "Pausa alternada"); }});
			v.push_back({"Salvar estado...", [this] { Push(StatePage(true)); }});
			v.push_back({"Carregar estado...", [this] { Push(StatePage(false)); }});
			v.push_back({"Console Tcl (F10)", [this] { msxpi_request_console(); done = true; }});
		}
		v.push_back({"Gerenciador de arquivos e editor de texto...", [this] {
			RunFileManager(MSXPI_ROOT, &host);
			s_Keys.clear(); msxpi_input_flush(); dirty = true;
		}});
		v.push_back({"Baixar da internet (acervo File-Hunter)...", [this] {
			RunDownloadBrowser(host);
			s_Keys.clear(); msxpi_input_flush(); dirty = true;
		}});
		v.push_back({net_started() ? std::string("Rede: ") + net_kind() + (net_url().empty() ? "" : "  " + net_url())
		                           : std::string("Rede (transferir arquivos pelo PC/celular)..."), [this] {
			RunNetworkScreen(host.Config());
			s_Keys.clear(); msxpi_input_flush(); dirty = true;
		}});
		v.push_back({"Opcoes (teclado, audio)", [this] { Push(OptionsPage()); }});
		v.push_back({"Salvar configuracao atual como padrao", [this] {
			auto& c = host.Config();
			if (host.Running()) { c.machine = host.CurrentMachine(); c.extensions = host.ActiveExtensions(); }
			SetStatus(c.Save(MSXPI_INI) ? "Salvo em " MSXPI_INI : "Erro ao gravar " MSXPI_INI, false);
		}});
		v.push_back({"Reiniciar (escolher MSX ou TIC-80)", [this] { result = MenuResult::Reboot; done = true; }});
		v.push_back({"Desligar (halt)", [this] { result = MenuResult::Halt; done = true; }});
		return v;
	};
	return p;
}

Page Menu::MachinePage()
{
	Page p;
	p.title = "Maquina (letra = busca)";
	p.build = [this]() {
		std::vector<Item> v;
		auto current = host.CurrentMachine();
		for (auto& m : host.Machines()) {
			v.push_back({(m == current ? "> " : "  ") + m, [this, m] {
				host.Config().machine = m;
				if (host.Running()) {
					// extensoes nao sobrevivem a troca de maquina: recoloca as configuradas
					Exec("machine " + TclQuote(m), "Maquina: " + m);
					for (auto& e : host.Config().extensions) host.Execute("ext " + TclQuote(e));
				} else {
					SetStatus("Maquina: " + m + " (salve e reinicie)", false);
				}
				Pop();
			}});
		}
		if (v.empty()) v.push_back({"(nenhuma maquina em " MSXPI_SHARE "/machines)", nullptr, true});
		return v;
	};
	return p;
}

Page Menu::ExtensionPage()
{
	Page p;
	p.title = "Extensoes ([x] = conectada)";
	p.build = [this]() {
		std::vector<Item> v;
		auto active = host.Running() ? host.ActiveExtensions() : host.Config().extensions;
		for (auto& e : host.Extensions()) {
			bool on = std::find(active.begin(), active.end(), e) != active.end();
			v.push_back({std::string(on ? "[x] " : "[ ] ") + e, [this, e, on] {
				auto& ex = host.Config().extensions;
				if (on) {
					ex.erase(std::remove(ex.begin(), ex.end(), e), ex.end());
					Exec("remove_extension " + TclQuote(e), "Removida: " + e);
				} else {
					if (std::find(ex.begin(), ex.end(), e) == ex.end()) ex.push_back(e);
					Exec("ext " + TclQuote(e), "Conectada: " + e + " (use Reset)");
				}
				dirty = true;
			}});
		}
		if (v.empty()) v.push_back({"(nenhuma extensao em " MSXPI_SHARE "/extensions)", nullptr, true});
		return v;
	};
	return p;
}

Page Menu::FilePage(const std::string& title, std::string dir, std::vector<std::string> exts,
                    std::function<void(const std::string&)> onPick, std::function<void()> onEject)
{
	auto cwd = std::make_shared<std::string>(dir);
	{ // diretorio inicial inexistente -> raiz
		DIR d;
		if (f_opendir(&d, cwd->c_str()) != FR_OK) *cwd = "/";
		else f_closedir(&d);
	}
	Page p;
	p.title = title + ": " + *cwd;
	p.build = [this, cwd, exts, onPick, onEject]() {
		std::vector<Item> v;
		pages.back().title = pages.back().title.substr(0, pages.back().title.find(':')) + ": " + *cwd;
		v.push_back({"[Ejetar / vazio]", onEject});
		if (*cwd != "/") {
			v.push_back({"[..]", [this, cwd] {
				auto s = cwd->find_last_of('/');
				*cwd = s == 0 ? "/" : cwd->substr(0, s);
				pages.back().focus = 0; dirty = true;
			}});
		}
		std::vector<std::string> dirs, files;
		DIR d;
		FILINFO fi;
		if (f_opendir(&d, cwd->c_str()) == FR_OK) {
			while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
				if (fi.fattrib & (AM_HID | AM_SYS)) continue;
				std::string n = fi.fname;
				if (n[0] == '.') continue;
				if (fi.fattrib & AM_DIR) { dirs.push_back(n); continue; }
				auto ln = lower(n);
				for (auto& e : exts) {
					if (ln.size() > e.size() && ln.compare(ln.size() - e.size(), e.size(), e) == 0) {
						files.push_back(n); break;
					}
				}
			}
			f_closedir(&d);
		}
		auto ci = [](const std::string& a, const std::string& b) { return lower(a) < lower(b); };
		std::sort(dirs.begin(), dirs.end(), ci);
		std::sort(files.begin(), files.end(), ci);
		for (auto& n : dirs) {
			v.push_back({"[" + n + "]", [this, cwd, n] {
				*cwd = (*cwd == "/" ? "" : *cwd) + "/" + n;
				pages.back().focus = 0; dirty = true;
			}});
		}
		for (auto& n : files) {
			v.push_back({n, [cwd, n, onPick] { onPick((*cwd == "/" ? "" : *cwd) + "/" + n); }});
		}
		return v;
	};
	return p;
}

Page Menu::OptionsPage()
{
	Page p;
	p.title = "Opcoes";
	p.build = [this]() {
		auto& c = host.Config();
		std::vector<Item> v;
		v.push_back({"Teclado: " + std::string(c.keyboard == "us" ? "US" : "ABNT2 (Brasil)"), [this] {
			auto& c = host.Config();
			c.keyboard = c.keyboard == "us" ? "abnt2" : "us";
			msxpi_input_configure(c.keyboard == "us" ? 0 : 1, 0);
			dirty = true;
		}});
		v.push_back({"Audio: " + std::string(c.audio == "hdmi" ? "so HDMI" : c.audio == "none" ? "desligado" : c.audio == "pwm" ? "so P2 (analogico)" : "HDMI + P2 juntos") + " (apos reiniciar)", [this] {
			auto& c = host.Config();
			c.audio = c.audio == "pwm" ? "hdmi" : c.audio == "hdmi" ? "none" : c.audio == "none" ? "both" : "pwm";
			dirty = true;
		}});
		v.push_back({"Testar o som (toca uma escala)", [this] {
			SetStatus(msxpi_audio_test(), false);
		}});
		static const char* const vsText[] = {"automatica (segue o GFX9000)", "sempre MSX", "sempre GFX9000"};
		int vs = c.videoSource == "msx" ? 1 : c.videoSource == "gfx9000" ? 2 : 0;
		v.push_back({std::string("Imagem com GFX9000/V9990: ") + vsText[vs], [this, vs] {
			static const char* const names[] = {"auto", "msx", "gfx9000"};
			host.Config().videoSource = names[(vs + 1) % 3];
			dirty = true;
		}});
		static const char* const sideText[] = {"desligado", "direita", "esquerda"};
		v.push_back({std::string("Painel LEDs/FPS: ") + sideText[overlay_side()], [this] {
			int s = (overlay_side() + 1) % 3;
			overlay_set_side(s);
			host.Config().overlay = overlay_side_name(s);
			dirty = true;
		}});
		if (host.Running()) {
			v.push_back({"Velocidade maxima (throttle) liga/desliga", [this] {
				Exec("set throttle [expr {![set throttle]}]", "Throttle alternado"); }});
			v.push_back({"Mostrar FPS", [this] {
				std::string r;
				host.Execute("openmsx_info fps", &r);
				SetStatus("FPS: " + r, false); }});
		}
		return v;
	};
	return p;
}

void Menu::Show()
{
	dirty = false;
	Page& page = pages.back();
	items = page.build();

	if (group) { lv_group_delete(group); group = nullptr; }
	lv_obj_t* old = screen;
	screen = lv_obj_create(nullptr);
	lv_obj_set_style_bg_color(screen, lv_color_hex(0x101828), 0);
	lv_obj_set_style_pad_all(screen, 4, 0);
	lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);

	lv_obj_t* title = lv_label_create(screen);
	lv_label_set_text(title, page.title.c_str());
	lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
	lv_obj_set_width(title, lv_pct(100));
	lv_obj_set_style_text_color(title, lv_color_hex(0xFFD000), 0);
	lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);

	if (!message.empty() && pages.size() == 1) {
		lv_obj_t* m = lv_label_create(screen);
		lv_label_set_text(m, message.c_str());
		lv_label_set_long_mode(m, LV_LABEL_LONG_MODE_WRAP);
		lv_obj_set_width(m, lv_pct(100));
		lv_obj_set_style_text_color(m, lv_color_hex(0xFF6060), 0);
		lv_obj_set_style_text_font(m, &lv_font_montserrat_12, 0);
	}

	list = lv_list_create(screen);
	lv_obj_set_width(list, lv_pct(100));
	lv_obj_set_flex_grow(list, 1);
	lv_obj_set_style_pad_row(list, 0, 0);

	group = lv_group_create();
	lv_group_set_wrap(group, true);
	buttons.clear();
	buttonTexts.clear();
	for (auto& it : items) {
		if (it.header) { lv_list_add_text(list, it.text.c_str()); continue; }
		lv_obj_t* b = lv_list_add_button(list, nullptr, it.text.c_str());
		lv_obj_set_style_pad_ver(b, 5, 0);
		lv_obj_set_style_bg_color(b, lv_color_hex(0x2850A0), LV_STATE_FOCUSED);
		lv_obj_set_style_text_color(b, lv_color_white(), LV_STATE_FOCUSED);
		lv_obj_add_event_cb(b, itemClicked, LV_EVENT_CLICKED, &it.action);
		lv_obj_add_flag(b, LV_OBJ_FLAG_SCROLL_ON_FOCUS); // a lista acompanha o foco das setas
		lv_group_add_obj(group, b);
		buttons.push_back(b);
		buttonTexts.push_back(lower(it.text));
	}

	status = lv_label_create(screen);
	lv_obj_set_width(status, lv_pct(100));
	lv_label_set_long_mode(status, LV_LABEL_LONG_MODE_DOTS);
	lv_obj_set_style_text_font(status, &lv_font_montserrat_12, 0);
	SetStatus(statusText.empty() ? std::string("Setas/Enter: escolher   Esc: voltar   ") +
	          (pages.size() == 1 ? "F12: sair" : "") : statusText, statusError);

	lv_indev_set_group(s_Keypad, group);
	lv_screen_load(screen);
	if (old) lv_obj_delete(old);

	if (!buttons.empty()) {
		int f = std::clamp(page.focus, 0, int(buttons.size()) - 1);
		lv_group_focus_obj(buttons[f]);
		lv_obj_scroll_to_view(buttons[f], LV_ANIM_OFF);
	}
}

void Menu::HandleTyped()
{
	if (s_Typed.empty() || buttons.empty()) { s_Typed.clear(); return; }
	char c = char(s_Typed.back());
	s_Typed.clear();
	lv_obj_t* cur = lv_group_get_focused(group);
	int start = 0;
	for (int i = 0; i < int(buttons.size()); ++i) if (buttons[i] == cur) start = i + 1;
	for (int k = 0; k < int(buttons.size()); ++k) {
		int i = (start + k) % int(buttons.size());
		auto t = buttonTexts[i];
		size_t pos = t.find_first_not_of(" >[]x");
		if (pos != std::string::npos && t[pos] == c) {
			lv_group_focus_obj(buttons[i]);
			lv_obj_scroll_to_view(buttons[i], LV_ANIM_OFF);
			return;
		}
	}
}

MenuResult Menu::Run()
{
	lvglInit();
	msxpi_input_flush();
	s_Keys.clear();
	s_Typed.clear();
	pages.push_back(RootPage());
	while (!done) {
		if (dirty) Show();
		pumpInput();
		lv_obj_set_flag(s_Cursor, LV_OBJ_FLAG_HIDDEN, !s_MouseSeen);
		// Esc e tratado aqui (voltar), o resto vai para o LVGL
		if (!s_Keys.empty() && s_Keys.front() == LV_KEY_ESC) {
			s_Keys.pop_front();
			Pop();
			continue;
		}
		// Home/End: primeiro/ultimo item
		if (!s_Keys.empty() && (s_Keys.front() == LV_KEY_HOME || s_Keys.front() == LV_KEY_END)) {
			bool home = s_Keys.front() == LV_KEY_HOME;
			s_Keys.pop_front();
			if (!buttons.empty()) {
				lv_obj_t* b = home ? buttons.front() : buttons.back();
				lv_group_focus_obj(b);
				lv_obj_scroll_to_view(b, LV_ANIM_OFF);
			}
			continue;
		}
		HandleTyped();
		// lembra o foco para quando a pagina for reconstruida
		if (lv_obj_t* f = group ? lv_group_get_focused(group) : nullptr) {
			for (int i = 0; i < int(buttons.size()); ++i) if (buttons[i] == f) pages.back().focus = i;
		}
		lv_timer_handler();
		msxpi_delay_us(5000);
	}
	// limpa a tela do menu
	if (group) { lv_indev_set_group(s_Keypad, nullptr); lv_group_delete(group); group = nullptr; }
	lv_obj_t* blank = lv_obj_create(nullptr);
	lv_obj_set_style_bg_color(blank, lv_color_black(), 0);
	lv_screen_load(blank);
	if (screen) lv_obj_delete(screen);
	screen = nullptr;
	lv_refr_now(s_Display);
	lv_obj_set_flag(s_Cursor, LV_OBJ_FLAG_HIDDEN, true);
	return result;
}

} // namespace

MenuResult RunMenu(MenuHost& host, const std::string& message)
{
	Menu menu(host, message);
	return menu.Run();
}
