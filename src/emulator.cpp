#include "emulator.h"
#include "menu.h"
#include <fatfs/ff.h>
#include "console.h"
#include "CliListener.hh"
#include "Interpreter.hh"
#include "InterpreterOutput.hh"
#include "GlobalCliComm.hh"
#include "overlay.h"
#include "sdcache.h"
#include "input.h"
#include "kernel.h"

#include "CommandLineParser.hh"
#include "Completer.hh"
#include "Display.hh"
#include "EventDistributor.hh"
#include "GlobalCommandController.hh"
#include "MSXException.hh"
#include "RenderSettings.hh"
#include "Reactor.hh"
#include "MSXMotherBoard.hh"
#include "Debugger.hh"
#include "Debuggable.hh"
#include "VideoSourceSetting.hh"
#include "HardwareConfig.hh"
#include "XMLElement.hh"
#include "TclObject.hh"
#include "Thread.hh"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace openmsx;

std::string TclQuote(const std::string& s)
{
	if (s.empty()) return "{}";
	bool plain = true;
	for (char c : s) {
		if (c == ' ' || c == '\t' || c == '{' || c == '}' || c == '[' || c == ']' ||
		    c == '$' || c == '"' || c == ';' || c == '\\') { plain = false; break; }
	}
	if (plain) return s;
	int depth = 0; bool balanced = true;
	for (char c : s) { if (c == '{') ++depth; else if (c == '}' && --depth < 0) { balanced = false; break; } }
	if (balanced && depth == 0 && s.back() != '\\') return '{' + s + '}';
	std::string r;
	for (char c : s) {
		if (c == ' ' || c == '{' || c == '}' || c == '[' || c == ']' || c == '$' ||
		    c == '"' || c == ';' || c == '\\') r += '\\';
		r += c;
	}
	return r;
}

namespace {

// Recebe LEDs, midias e mensagens do openMSX para o painel (overlay) e
// repassa as mensagens ao log (sem ouvintes o openMSX as mandava ao stderr).
class OverlayListener final : public CliListener
{
public:
	void log(CliComm::LogLevel level, std::string_view message, float) noexcept override
	{
		std::string m(message);
		CLogger::Get()->Write("openmsx", level == CliComm::LogLevel::WARNING ? LogWarning :
		                      level == CliComm::LogLevel::LOGLEVEL_ERROR ? LogError : LogNotice, "%s", m.c_str());
		if (level != CliComm::LogLevel::PROGRESS) overlay_message(m.c_str());
	}

	void update(CliComm::UpdateType type, std::string_view, std::string_view name,
	            std::string_view value) noexcept override
	{
		using enum CliComm::UpdateType;
		if (type == LED) {
			static constexpr std::pair<std::string_view, int> map[] = {
				{"power", OVL_POWER}, {"caps", OVL_CAPS}, {"kana", OVL_KANA},
				{"pause", OVL_PAUSE}, {"turbo", OVL_TURBO}, {"FDD", OVL_FDD}};
			for (auto& [n, led] : map) if (n == name) overlay_set_led(led, value == "on");
		} else if (type == MEDIA) {
			std::string v(value);
			auto slash = v.find_last_of('/');
			if (slash != std::string::npos) v.erase(0, slash + 1);
			overlay_message((std::string(name) + ": " + (v.empty() ? "vazio" : v)).c_str());
		} else if (type == SETTING) {
			if (name == "pause") {
				overlay_set_led(OVL_PAUSE, value == "true");
				overlay_message(value == "true" ? "Pausa" : "Continuando");
			} else if (name == "fastforward")
				overlay_message(value == "true" ? "Avanco rapido: ligado" : "Avanco rapido: desligado");
			else if (name == "throttle")
				overlay_message(value == "true" ? "Velocidade normal" : "Velocidade maxima (sem limite)");
			else if (name == "mute")
				overlay_message(value == "true" ? "Som mudo" : "Som ligado");
		}
	}
};

// Junta o que os comandos escrevem com 'puts' (mostrado no console Tcl)
class CaptureOutput final : public InterpreterOutput
{
public:
	std::string text;
	void output(std::string_view t) override { text += t; }
	unsigned getOutputColumns() const override { return 80; }
	std::vector<std::string> completions;
	void setCompletions(std::vector<CompletionCandidate> c) override
	{
		completions.clear();
		for (auto& x : c) completions.push_back(x.display());
	}
};

// Com GFX9000/V9990 ha duas imagens (MSX e GFX9000) e so uma saida HDMI. No modo
// automatico mostra o GFX9000 enquanto o programa mantiver a tela dele ligada
// (bit DISP do registro 8 do V9990) e volta para o MSX quando ela desligar.
// Painel: nome da maquina, RAM total e processadores de video, lidos da
// configuracao (XML) da maquina e das extensoes. Recalcula quando a maquina ou
// as extensoes mudam.
static void scanConfig(const XMLElement& e, unsigned& ramKB, std::string& vdp, std::string& v9990)
{
	std::string_view n = e.getName();
	if (n == "MemoryMapper" || n == "PanasonicRAM" || n == "MusicalMemoryMapper") {
		ramKB += unsigned(std::max(0, e.getChildDataAsInt("size", 0)));
	} else if (n == "RAM" && e.getAttributeValue("id", "").starts_with("Main RAM")) {
		int bytes = e.getChildDataAsInt("size", 0);
		if (bytes <= 0)
			for (const auto* m : e.getChildren("mem")) bytes += m->getAttributeValueAsInt("size", 0);
		ramKB += unsigned(std::max(0, bytes)) / 1024;
	} else if (n == "VDP" && vdp.empty()) {
		vdp = std::string(e.getChildData("version", "VDP"));
	} else if (n == "V9990") {
		v9990 = "V9990";
	}
	for (const auto& c : e.getChildren()) scanConfig(c, ramKB, vdp, v9990);
}

static void updatePanel(Reactor& reactor)
{
	static const void* lastBoard = nullptr;
	static std::string lastMachine;
	static size_t lastExt = ~size_t(0);
	static unsigned tick = 0;
	if (++tick % 16) return;
	MSXMotherBoard* mb = reactor.getMotherBoard();
	if (!mb) return;
	auto& vs = mb->getVideoSource();
	overlay_set_video_source(vs.getValue().getString() == "GFX9000" ? 1 : 0);
	const auto& exts = mb->getExtensions();
	if (mb == lastBoard && exts.size() == lastExt && mb->getMachineName() == lastMachine) return;
	lastBoard = mb;
	lastMachine = std::string(mb->getMachineName());
	lastExt = exts.size();
	unsigned ramKB = 0;
	std::string vdp, v9990, name, code;
	if (const HardwareConfig* hc = mb->getMachineConfig()) {
		const XMLElement& root = hc->getConfig();
		if (const XMLElement* info = root.findChild("info")) {
			std::string manuf(info->getChildData("manufacturer", ""));
			code = std::string(info->getChildData("code", ""));
			name = manuf.empty() ? code : code.empty() ? manuf : manuf + " " + code;
		}
		scanConfig(root, ramKB, vdp, v9990);
	}
	for (const auto& ext : exts) scanConfig(ext->getConfig(), ramKB, vdp, v9990);
	if (name.empty()) {
		name = std::string(mb->getMachineName());
		std::replace(name.begin(), name.end(), '_', ' ');
	}
	if (code.empty()) code = name;
	overlay_set_machine(name.c_str(), code.c_str(), ramKB, vdp.c_str(), v9990.c_str());
}

static void autoVideoSource(Reactor& reactor)
{
	static unsigned tick = 0;
	if (++tick % 8) return;
	MSXMotherBoard* mb = reactor.getMotherBoard();
	if (!mb) return;
	auto& vs = mb->getVideoSource();
	bool hasGfx = false;
	for (auto name : vs.getPossibleValues()) if (name == "GFX9000") hasGfx = true;
	if (!hasGfx) return;
	const std::string& mode = CKernel::Get()->Config().videoSource;
	const char* want;
	if (mode == "msx") want = "MSX";
	else if (mode == "gfx9000") want = "GFX9000";
	else {
		Debuggable* regs = mb->getDebugger().findDebuggable("Sunrise GFX9000 regs");
		want = regs && (regs->read(8) & 0x80) ? "GFX9000" : "MSX";
	}
	if (vs.getValue().getString() != want) vs.setValue(TclObject(want));
}

class Host final : public MenuHost
{
public:
	explicit Host(Reactor* r) : reactor(r) {}

	bool Running() const override { return reactor != nullptr; }

	std::string Execute(const std::string& cmd, std::string* result) override
	{
		if (!reactor) return "emulador parado";
		CaptureOutput cap;
		auto& interp = reactor->getInterpreter();
		interp.setOutput(&cap);
		std::string err;
		try {
			auto r = reactor->getGlobalCommandController().executeCommand(cmd);
			if (result) {
				*result = cap.text;
				if (!result->empty() && result->back() == '\n' && r.getString().empty()) result->pop_back();
				*result += std::string(r.getString());
			}
		} catch (MSXException& e) {
			err = cap.text + e.getMessage();
		} catch (std::exception& e) {
			err = cap.text + e.what();
		}
		interp.setOutput(nullptr);
		return err;
	}

	MSXPiConfig& Config() override { return CKernel::Get()->Config(); }

	std::string Complete(const std::string& line, std::vector<std::string>* candidates) override
	{
		if (!reactor) return line;
		CaptureOutput cap;
		auto& interp = reactor->getInterpreter();
		interp.setOutput(&cap);
		Completer::setOutput(&cap);
		std::string r = line;
		try {
			r = reactor->getGlobalCommandController().tabCompletion(line);
		} catch (...) {
		}
		Completer::setOutput(nullptr);
		interp.setOutput(nullptr);
		if (candidates) *candidates = std::move(cap.completions);
		return r;
	}

	std::vector<std::string> Machines() override { return safeList("machines"); }
	std::vector<std::string> Extensions() override { return safeList("extensions"); }

	std::vector<std::string> ActiveExtensions() override
	{
		std::vector<std::string> out;
		std::string r;
		if (!reactor || !Execute("list_extensions", &r).empty()) return out;
		// resultado e uma lista Tcl simples de nomes
		TclObject list(r);
		try {
			auto& interp = reactor->getInterpreter();
			for (unsigned i = 0, n = list.getListLength(interp); i < n; ++i)
				out.emplace_back(list.getListIndex(interp, i).getString());
		} catch (MSXException&) {}
		// list_extensions tambem lista cartuchos (ROMs): mantem so extensoes conhecidas
		auto known = Extensions();
		std::erase_if(out, [&](const std::string& e) {
			return std::find(known.begin(), known.end(), e) == known.end();
		});
		return out;
	}

	std::string CurrentMachine() override
	{
		std::string r;
		if (reactor && Execute("machine_info config_name", &r).empty()) return r;
		return Config().machine;
	}

private:
	static std::vector<std::string> safeList(const char* type)
	{
		try { return Reactor::getHwConfigs(type); } catch (...) { return {}; }
	}

	Reactor* reactor;
};

std::vector<std::string> buildArgs(const MSXPiConfig& c)
{
	std::vector<std::string> a = {"openmsx"};
	if (!c.machine.empty()) { a.push_back("-machine"); a.push_back(c.machine); }
	for (auto& e : c.extensions) if (!e.empty()) { a.push_back("-ext"); a.push_back(e); }
	if (!c.carta.empty())    { a.push_back("-carta"); a.push_back(c.carta); }
	if (!c.cartb.empty())    { a.push_back("-cartb"); a.push_back(c.cartb); }
	if (!c.diska.empty())    { a.push_back("-diska"); a.push_back(c.diska); }
	if (!c.diskb.empty())    { a.push_back("-diskb"); a.push_back(c.diskb); }
	if (!c.hda.empty())      { a.push_back("-hda"); a.push_back(c.hda); }
	if (!c.cassette.empty()) { a.push_back("-cassetteplayer"); a.push_back(c.cassette); }
	a.insert(a.end(), c.extraArgs.begin(), c.extraArgs.end());
	return a;
}

MenuResult errorMenu(const std::string& msg)
{
	CKernel::Get()->BootStepsDone();
	CKernel::Get()->StopWatchdog();
	CKernel::Get()->StatusText("Error starting the emulator", "Opening the menu...");
	Host host(nullptr);
	return RunMenu(host, msg);
}

} // namespace

extern "C" void msxpi_where(const char* where);

bool EmulatorMain()
{
	auto& cfg = CKernel::Get()->Config();
	if (!CKernel::Get()->StorageMounted()) {
		CKernel::Get()->StatusText("/msxpi folder not found",
			"Copy the msxpi folder to the SD card");
	} else {
		CKernel::Get()->StatusText(MSXPI_TITLE, ("Starting " + (cfg.machine.empty() ? std::string("default machine") : cfg.machine)).c_str());
	}

	std::string error;
	try {
		Thread::setMainThread();
		CKernel::Get()->BootStep("openMSX: starting");
		Reactor reactor;
		auto args = buildArgs(cfg);
		std::vector<char*> argv;
		for (auto& s : args) argv.push_back(s.data());
		CKernel::Get()->BootStep("openMSX: loading the machine");
		CommandLineParser parser(reactor);
		parser.parse(std::span<char*>(argv.data(), argv.size()));
		reactor.getGlobalCliComm().addListener(std::make_unique<OverlayListener>());

		CKernel::Get()->BootStep("openMSX: startup scripts");
		reactor.runStartupScripts(parser);
		auto& display = reactor.getDisplay();
		auto& render = display.getRenderSettings().getRendererSetting();
		if (render.getEnum() == RenderSettings::RendererID::UNINITIALIZED) {
			render.setValue(render.getDefaultValue());
			reactor.getEventDistributor().deliverEvents();
		}
		if (parser.getParseStatus() == CommandLineParser::Status::RUN) {
			CKernel::Get()->BootStep("openMSX: powering on the machine");
			reactor.powerOn();
		}
		CKernel::Get()->BootStepsDone();
		Host host(&reactor);
		// Os atalhos padrao do openMSX usam o console/OSD, que nao existem aqui:
		// refaz os que servem. Os procs vem de share/scripts (via share/init.tcl);
		// se o cartao nao os tiver, define versoes minimas.
		static const char* const hotkeys[] = {
			"bind_default PAUSE {set pause [expr {![set pause]}]}",
			"bind_default F9 {set fastforward [expr {![set fastforward]}]}",
			"unbind_default F10", "unbind_default F11", "unbind_default F12",
			"unbind_default ALT+RETURN", "unbind_default PRINTSCREEN",
			"if {[info commands toggle] eq {}} {"
			"  proc toggle {name} { global $name; set $name [expr {![set $name]}] } }",
			"if {[info commands savestate] eq {}} {"
			"  proc savestate {{name quicksave}} {"
			"  store_machine [machine] \"" MSXPI_SAVESTATES "/$name.oms\"; return $name } }",
			"if {[info commands loadstate] eq {}} {"
			"  proc loadstate {{name quicksave}} {"
			"  set new [restore_machine \"" MSXPI_SAVESTATES "/$name.oms\"]; set old [machine];"
			"  if {$old ne \"\"} { delete_machine $old }; activate_machine $new; return $name } }",
			// sem PNG no Pi
			"proc screenshot {args} { error \"screenshot: nao disponivel no MSXPi\" }",
			"bind_default ALT+F8 {savestate}",
			"bind_default ALT+F7 {loadstate}",
		};
		f_mkdir(MSXPI_ROOT "/user");
		f_mkdir(MSXPI_SAVESTATES);
		for (const char* c : hotkeys) {
			auto err = host.Execute(c, nullptr);
			if (!err.empty()) CLogger::Get()->Write("msxpi", LogWarning, "%s: %s", c, err.c_str());
		}
		for (auto& c : cfg.commands) {
			auto err = host.Execute(c, nullptr);
			if (!err.empty()) CLogger::Get()->Write("msxpi", LogWarning, "%s: %s", c.c_str(), err.c_str());
		}
		display.repaint();

		CKernel::Get()->StartWatchdog();
		while (true) {
			msxpi_where("emulando (reactor.runOnce)");
			if (!reactor.runOnce()) break;
			msxpi_where("emulador: entre quadros");
			autoVideoSource(reactor);
			updatePanel(reactor);
			overlay_service();
			sdcache_service();
			if (msxpi_console_requested()) {
				msxpi_console_clear_request();
				msxpi_audio_pause(1);
				CKernel::Get()->StopWatchdog();
				RunConsole(host);
				CKernel::Get()->StartWatchdog();
				msxpi_input_flush();
				msxpi_audio_pause(0);
				display.repaint();
			}
			if (msxpi_menu_requested()) {
				msxpi_menu_clear_request();
				msxpi_audio_pause(1);
				CKernel::Get()->StopWatchdog();
				MenuResult r = RunMenu(host, {});
				CKernel::Get()->StartWatchdog();
				msxpi_input_flush();
				msxpi_audio_pause(0);
				if (r == MenuResult::Reboot) return true;
				if (r == MenuResult::Halt) return false;
				display.repaint();
			}
		}
		return false; // comando "exit"
	} catch (FatalError& e) {
		error = e.getMessage();
	} catch (MSXException& e) {
		error = e.getMessage();
	} catch (std::exception& e) {
		error = e.what();
	} catch (...) {
		error = "erro desconhecido";
	}
	CLogger::Get()->Write("msxpi", LogError, "%s", error.c_str());
	if (const char* sp = CKernel::Get()->StorageProblem(); sp && *sp) {
		error = "Sem /msxpi no cartao SD. " + std::string(sp) + "\n" + error;
	}
	return errorMenu(error) != MenuResult::Halt;
}
