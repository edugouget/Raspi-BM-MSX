// MSXPi - teste no PC (Linux x86): mesmo nucleo openMSX + mini-Tcl + shim SDL,
// com uma "plataforma" falsa que grava quadros em PPM. Uso:
//   hosttest <share> <user> <segundos> <saida-prefixo> [args do openMSX...]
#include "msxpi_platform.h"

#include "CommandLineParser.hh"
#include "Display.hh"
#include "EventDistributor.hh"
#include "GlobalCommandController.hh"
#include "MSXException.hh"
#include "RenderSettings.hh"
#include "Reactor.hh"
#include "TclObject.hh"
#include "Thread.hh"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <unistd.h>
#include <sched.h>
#include <vector>

static std::string g_prefix = "frame";
static int g_frames = 0;
static uint64_t g_audioFrames = 0;

extern "C" uint64_t msxpi_time_ns(void)
{
	timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
	return uint64_t(ts.tv_sec) * 1000000000u + uint64_t(ts.tv_nsec);
}
extern "C" void msxpi_delay_us(uint32_t us) { usleep(us); }
extern "C" void msxpi_yield(void) { sched_yield(); }
extern "C" void msxpi_log(const char* t) { fprintf(stderr, "[log] %s\n", t); }
extern "C" void msxpi_platform_poll(void) {}
extern "C" int msxpi_input_next(msxpi_input_event*) { return 0; }
extern "C" int msxpi_menu_scancode(void) { return 0x45; }
extern "C" void msxpi_request_menu(void) {}
extern "C" void msxpi_request_console(void) {}
extern "C" int msxpi_video_hires(void) { return 0; }
extern "C" void msxpi_video_present_hi(const uint32_t* const*, int) {}
extern "C" int msxpi_keyboard_layout(void) { return 1; }
extern "C" int msxpi_audio_open(int freq, int) { return freq ? freq : 44100; }
extern "C" void msxpi_audio_close(void) {}
extern "C" int msxpi_audio_write(const float*, int n) { g_audioFrames += unsigned(n); return n; }
extern "C" int msxpi_audio_queued(void) { return 0; }
extern "C" void msxpi_audio_clear(void) {}
extern "C" void msxpi_audio_pause(int) {}
extern "C" void msxpi_hd_activity(void) {}
extern "C" void msxpi_video_flush(void) {}

extern "C" void msxpi_video_present(const uint32_t* const* lines, int numLines)
{
	++g_frames;
	if (g_frames % 50 != 0) return;
	std::string name = g_prefix + std::to_string(g_frames) + ".ppm";
	FILE* f = fopen(name.c_str(), "wb");
	if (!f) return;
	fprintf(f, "P6\n320 %d\n255\n", numLines);
	for (int y = 0; y < numLines; ++y) {
		for (int x = 0; x < 320; ++x) {
			uint32_t p = lines[y][x];
			unsigned char rgb[3] = {uint8_t(p), uint8_t(p >> 8), uint8_t(p >> 16)};
			fwrite(rgb, 1, 3, f);
		}
	}
	fclose(f);
}

using namespace openmsx;

int main(int argc, char** argv)
{
	if (argc < 5) { fprintf(stderr, "uso: %s share user segundos prefixo [args]\n", argv[0]); return 2; }
	setenv("OPENMSX_SYSTEM_DATA", argv[1], 1);
	setenv("OPENMSX_HOME", argv[2], 1);
	double seconds = atof(argv[3]);
	g_prefix = argv[4];
	std::vector<char*> args = {argv[0]};
	for (int i = 5; i < argc; ++i) args.push_back(argv[i]);

	try {
		Thread::setMainThread();
		Reactor reactor;
		CommandLineParser parser(reactor);
		parser.parse(std::span<char*>(args.data(), args.size()));
		reactor.runStartupScripts(parser);
		auto& display = reactor.getDisplay();
		auto& render = display.getRenderSettings().getRendererSetting();
		if (render.getEnum() == RenderSettings::RendererID::UNINITIALIZED) {
			render.setValue(render.getDefaultValue());
			reactor.getEventDistributor().deliverEvents();
		}
		if (parser.getParseStatus() == CommandLineParser::Status::RUN) reactor.powerOn();
		display.repaint();

		auto& gcc = reactor.getGlobalCommandController();
		for (const char* cmd : {"machine_info config_name", "list_extensions", "openmsx_info version",
		                        "set renderer", "set throttle", "expr {6*7}"}) {
			try {
				auto r = gcc.executeCommand(cmd);
				printf("tcl> %s  =>  %s\n", cmd, std::string(r.getString()).c_str());
			} catch (MSXException& e) {
				printf("tcl> %s  !!  %s\n", cmd, e.getMessage().c_str());
			}
		}
		// comandos extras: MSXPI_CMDS="cmd1;;cmd2;;..." (executados apos 1 s de emulacao)
		std::vector<std::string> extra;
		if (const char* e = getenv("MSXPI_CMDS")) {
			std::string all = e; size_t pos;
			while ((pos = all.find(";;")) != std::string::npos) { extra.push_back(all.substr(0, pos)); all.erase(0, pos + 2); }
			if (!all.empty()) extra.push_back(all);
		}
		uint64_t t1 = msxpi_time_ns() + 1000000000u;
		while (reactor.runOnce() && msxpi_time_ns() < t1) {}
		for (auto& cmd : extra) {
			try {
				auto r = gcc.executeCommand(cmd);
				printf("tcl> %s  =>  %s\n", cmd.c_str(), std::string(r.getString()).c_str());
			} catch (MSXException& e) {
				printf("tcl> %s  !!  %s\n", cmd.c_str(), e.getMessage().c_str());
			}
		}
		uint64_t end = msxpi_time_ns() + uint64_t(seconds * 1e9);
		while (reactor.runOnce() && msxpi_time_ns() < end) {}
		printf("quadros apresentados: %d, frames de audio: %llu\n", g_frames, (unsigned long long)g_audioFrames);
		return 0;
	} catch (FatalError& e) {
		printf("ERRO FATAL: %s\n", e.getMessage().c_str());
	} catch (MSXException& e) {
		printf("ERRO: %s\n", e.getMessage().c_str());
	} catch (std::exception& e) {
		printf("ERRO std: %s\n", e.what());
	}
	return 1;
}
