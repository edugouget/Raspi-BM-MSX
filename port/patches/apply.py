#!/usr/bin/env python3
"""
MSXPi - aplica as alteracoes pontuais ao codigo do openMSX (arvore de staging).

Cada patch e uma substituicao exata: o texto antigo precisa aparecer
EXATAMENTE uma vez no arquivo, senao o script falha (assim uma atualizacao do
openMSX que mude o trecho e detectada na hora, em vez de gerar um build errado).

Uso: apply.py <diretorio-src-do-openmsx>
"""
import sys
from pathlib import Path

PATCHES = [
    # --- MSXPi: o .filecache (SHA1 das ROMs) so era gravado ao encerrar o
    # openMSX, o que no Pi nunca acontece: toda partida relia e recalculava o
    # SHA1 de todas as ROMs. Grava logo apos cada varredura.
    ("file/FilePoolCore.cc", """			if (result.file.is_open()) {
				if (progress.printed) {
					reportProgress(tmpStrCat("Found file with sha1sum ", sha1sum), 1.0f);
				}
				return result;""", """			if (result.file.is_open()) {
				if (progress.printed) {
					reportProgress(tmpStrCat("Found file with sha1sum ", sha1sum), 1.0f);
				}
				if (needWrite) { writeSha1sums(); needWrite = false; }
				return result;"""),
    ("file/FilePoolCore.cc", """		reportProgress(tmpStrCat("Did not find file with sha1sum ", sha1sum), 1.0f);
	}
	return result; // not found""", """		reportProgress(tmpStrCat("Did not find file with sha1sum ", sha1sum), 1.0f);
	}
	if (needWrite) { writeSha1sums(); needWrite = false; }
	return result; // not found"""),
    # --- MSXPi: o hash Tiger do HD so serve ao reverse/savestate (desligados
    # para HD no Pi); atualiza-lo custava um fstat no cartao a cada setor gravado
    ("ide/HD.cc", """	tigerTree->notifyChange(sector * sizeof(buf), sizeof(buf),
	                        file.getModificationDate());
""", """	// MSXPi: sem atualizar o hash Tiger (custava um fstat por setor)
"""),
    # --- sem console ImGui, Completer::output fica nulo: 'help' derrubava o emulador
    ("commands/Completer.cc", "\treturn format(input, output->getOutputColumns() - 1);\n",
     "\treturn format(input, (output ? output->getOutputColumns() : 80) - 1);\n"),
    # --- Interpreter::output nao era inicializado (no openMSX o console ImGui o
    # define); 'puts' na partida derrubava o emulador
    ("commands/Interpreter.hh", '\tInterpreterOutput* output;\n', '\tInterpreterOutput* output = nullptr;\n'),
    # --- savestate: nao calcula o hash (tiger tree) do HD inteiro a cada save/load
    # (HDs de GB levariam minutos no Pi). Estados com hash continuam conferidos.
    ("ide/HD.cc",
     '\t\t\tif constexpr (!Archive::IS_LOADER) {\n\t\t\t\toldTiger = getTigerTreeHash();\n\t\t\t}\n',
     '\t\t\t// MSXPi: sem hash ao salvar\n'),
    ("ide/HD.cc",
     '\t\t\t\tstd::string newTiger = getTigerTreeHash();\n\t\t\t\tmismatch = oldTiger != newTiger;\n',
     '\t\t\t\tmismatch = !oldTiger.empty() && oldTiger != getTigerTreeHash();\n'),
    # --- HD novo: com ftruncate o FatFs so aloca os clusters (nao zera). Zera o
    # inicio (MBR/tabela de particoes/boot) para o Nextor ver um disco limpo ----
    ("ide/HD.cc",
     """			file.truncate(size_t(config.getChildDataAsInt("size", 0)) * 1024 * 1024);
			filesize = file.getSize();
""",
     """			file.truncate(size_t(config.getChildDataAsInt("size", 0)) * 1024 * 1024);
			filesize = file.getSize();
			// MSXPi: o FAT nao zera clusters alocados; limpa o inicio do disco
			static constexpr std::array<uint8_t, 4096> zeros = {};
			for (size_t pos = 0; pos < std::min<size_t>(filesize, 64 * 1024); pos += zeros.size()) {
				file.seek(pos);
				file.write(std::span(zeros).first(std::min(zeros.size(), filesize - pos)));
			}
			file.seek(0);
"""),

    # --- newlib nao tem std::aligned_alloc em <cstdlib> -----------------------
    ("utils/MemoryOps.cc",
     "\tvoid* result = std::aligned_alloc(alignment, size);",
     "\tvoid* result = ::memalign(alignment, size); // MSXPi: newlib"),
    ("utils/MemoryOps.cc",
     '#include "MemoryOps.hh"\n',
     '#include "MemoryOps.hh"\n#include <malloc.h> // MSXPi\n'),

    # --- Debugger: expressoes de 'watch' moram no ImGui; usamos um vetor local -
    ("debugger/Debugger.cc",
     "\treturn motherBoard.getReactor().getImGuiManager().watchExpr->getWatchExprs();",
     "\tstatic std::vector<ImGuiWatchExpr::WatchExpr> exprs; // MSXPi: sem ImGui\n\treturn exprs;"),

    # --- Plugaveis que dependem de threads/sockets/GL nao existem no bare-metal -
    ("PluggableFactory.cc",
     '#include "MidiInReader.hh"\n', ""),
    ("PluggableFactory.cc",
     '#include "Plotter.hh"\n', ""),
    ("PluggableFactory.cc",
     '#include "RS232Net.hh"\n#include "RS232Raw.hh"\n#include "RS232Tester.hh"\n', ""),
    ("PluggableFactory.cc",
     """	controller.registerPluggable(std::make_unique<RS232Tester>(
		eventDistributor, scheduler, commandController));
	controller.registerPluggable(std::make_unique<RS232Net>(
		eventDistributor, scheduler, commandController));
	controller.registerPluggable(std::make_unique<RS232Raw>(
		eventDistributor, scheduler, commandController));
""", "\t// MSXPi: RS232Tester/RS232Net/RS232Raw indisponiveis (threads/sockets)\n"),
    ("PluggableFactory.cc",
     """#ifndef _WIN32
	// Devices and pipes are not usable as files on Windows, and MidiInReader""",
     """#if !defined(_WIN32) && !MSXPI
	// Devices and pipes are not usable as files on Windows, and MidiInReader"""),
    ("PluggableFactory.cc",
     """	controller.registerPluggable(std::make_unique<MSXPlotter>(
		motherBoard));
""", "\t// MSXPi: MSXPlotter usa OpenGL para desenhar o papel\n"),
    # --- newlib-circle: struct dirent nao tem d_type -> sempre usa stat() -----
    ("file/foreach_file.hh",
     "\t\t\t\tauto type = needStat ? static_cast<unsigned char>(DT_UNKNOWN) : d->d_type;",
     "\t\t\t\tauto type = static_cast<unsigned char>(DT_UNKNOWN); // MSXPi: sem d_type"),
    ("file/foreach_file.hh",
     "namespace openmsx {",
     "#ifndef DT_UNKNOWN // MSXPi: newlib-circle\n#define DT_UNKNOWN 0\n#define DT_DIR 4\n#define DT_REG 8\n#endif\n\nnamespace openmsx {"),

    # --- FatFs via newlib nao implementa utime() -------------------------------
    ("fdc/MSXtar.cc",
     "\tutime(resultFile.c_str(), &uTim);",
     "#if !MSXPI\n\tutime(resultFile.c_str(), &uTim);\n#else\n\t(void)uTim; (void)resultFile; // MSXPi: sem utime()\n#endif"),

    # --- includes que vinham indiretamente no Linux -----------------------------
    ("debugger/Tracer.cc", '#include "Tracer.hh"\n', '#include "Tracer.hh"\n#include <fstream> // MSXPi\n'),
    ("events/Socket.cc", '#include "Socket.hh"\n', '#include "Socket.hh"\n#include <arpa/inet.h> // MSXPi\n'),
    # --- Reactor: um passo do laco principal, para o MSXPi intercalar o menu ---
    ("Reactor.hh", "\tvoid run();\n", "\tvoid run();\n\tbool runOnce(); // MSXPi: uma iteracao de run(); false ao sair\n\tvoid requestQuit() { running = false; } // MSXPi\n"),
    ("Reactor.cc",
     """void Reactor::run()
{
	bool blocked = (blockedCounter > 0) || !activeBoard;
	while (running) {""",
     """bool Reactor::runOnce() // MSXPi
{
	bool blocked = (blockedCounter > 0) || !activeBoard;
	{
		static constexpr int MAX_WAIT_MS = 8;
		std::optional<int> timeoutMs;
		if (blocked) {
			auto nextTime = getRTScheduler().getNextTime();
			timeoutMs = !nextTime ? MAX_WAIT_MS
			          : std::clamp(narrow<int>(int64_t(*nextTime - Timer::getTime()) / 1000), 0, MAX_WAIT_MS);
		}
		eventDistributor->deliverEvents(timeoutMs);
		blocked = (blockedCounter > 0) || !activeBoard;
		if (!blocked) {
			auto copy = activeBoard;
			copy->execute();
		}
	}
	return running;
}

void Reactor::run()
{
	bool blocked = (blockedCounter > 0) || !activeBoard;
	while (running) {"""),

    # --- init.tcl e opcional: o mini-Tcl do MSXPi nao roda os scripts do openMSX
    ("Reactor.cc",
     """	} catch (FileException& e) {
		throw FatalError("Couldn't execute \\"<openmsx>/share/init.tcl\\": ", e.getMessage(), "\\n"
		                 "Most likely you have an incomplete openMSX installation!!!");
	}""",
     """	} catch (MSXException& e) { // MSXPi: aviso em vez de erro fatal
		getCliComm().printWarning("init.tcl: ", e.getMessage());
	}"""),
    # --- dispositivos de rede (sockets/threads) indisponiveis no bare-metal
    ("DeviceFactory.cc", '#include "SMXWiFi.hh"\n', '#if !MSXPI\n#include "SMXWiFi.hh"\n#endif\n'),
    ("DeviceFactory.cc", '#include "UnapiNet.hh"\n', '#if !MSXPI\n#include "UnapiNet.hh"\n#endif\n'),
    ("DeviceFactory.cc", '#include "MSXPiDevice.hh"\n', '#if !MSXPI\n#include "MSXPiDevice.hh"\n#endif\n'),
    ("DeviceFactory.cc",
     '\t} else if (type == "UnapiNet") {\n\t\tresult = std::make_unique<UnapiNet>(conf);\n',
     '#if !MSXPI\n\t} else if (type == "UnapiNet") {\n\t\tresult = std::make_unique<UnapiNet>(conf);\n#endif\n'),
    ("DeviceFactory.cc",
     '\t} else if (type == "SMXWiFi") {\n\t\tresult = std::make_unique<SMXWiFi>(conf);\n',
     '#if !MSXPI\n\t} else if (type == "SMXWiFi") {\n\t\tresult = std::make_unique<SMXWiFi>(conf);\n#endif\n'),
    ("DeviceFactory.cc",
     '\t} else if (type == "MSXPiDevice") {\n\t\tresult = std::make_unique<MSXPiDevice>(conf);\n',
     '#if !MSXPI\n\t} else if (type == "MSXPiDevice") {\n\t\tresult = std::make_unique<MSXPiDevice>(conf);\n#endif\n'),

    # --- sem conexoes de controle externas (stdio/socket)
    ("CommandLineParser.cc", '#include "CliConnection.hh"\n', '#if !MSXPI\n#include "CliConnection.hh"\n#endif\n'),
    ("CommandLineParser.cc",
     '\tif (type == "stdio") {\n\t\tconnection = std::make_unique<StdioConnection>(\n\t\t\tcontroller, distributor);\n',
     '\tif (false) {\n#if !MSXPI\n\t} else if (type == "stdio") {\n\t\tconnection = std::make_unique<StdioConnection>(\n\t\t\tcontroller, distributor);\n#endif\n'),
    ("events/GlobalCliComm.cc", '#include "CliConnection.hh"\n', '#if !MSXPI\n#include "CliConnection.hh"\n#endif\n'),
    ("events/GlobalCliComm.cc",
     '\tif (allowExternalCommands) {\n\t\tif (auto* conn = dynamic_cast<CliConnection*>(p)) {\n\t\t\tconn->start();\n\t\t}\n\t}\n',
     '#if !MSXPI\n\tif (allowExternalCommands) {\n\t\tif (auto* conn = dynamic_cast<CliConnection*>(p)) {\n\t\t\tconn->start();\n\t\t}\n\t}\n#endif\n'),
    ("events/GlobalCliComm.cc",
     '\tfor (const auto& listener : listeners) {\n\t\tif (auto* conn = dynamic_cast<CliConnection*>(listener.get())) {\n\t\t\tconn->start();\n\t\t}\n\t}\n',
     '#if !MSXPI\n\tfor (const auto& listener : listeners) {\n\t\tif (auto* conn = dynamic_cast<CliConnection*>(listener.get())) {\n\t\t\tconn->start();\n\t\t}\n\t}\n#endif\n'),
    ("events/GlobalCliComm.cc",
     '\tstd::erase_if(listeners, [](auto& l) {\n\t\tauto* s = dynamic_cast<SocketConnection*>(l.get());\n\t\treturn s && s->isClosed(); // closed from the client side\n\t});\n',
     '#if !MSXPI\n\tstd::erase_if(listeners, [](auto& l) {\n\t\tauto* s = dynamic_cast<SocketConnection*>(l.get());\n\t\treturn s && s->isClosed(); // closed from the client side\n\t});\n#endif\n'),

    # --- OSD sem OpenGL: recorte (scissor) vira no-op; widgets nao podem ser criados
    ("console/OSDWidget.cc", '#include "GLUtil.hh"\n', ''),
    ("console/OSDWidget.cc",
     'GLScopedClip::GLScopedClip(const OutputSurface& output, vec2 xy, vec2 wh)\n{',
     'GLScopedClip::GLScopedClip(const OutputSurface&, vec2, vec2) {}\n#if !MSXPI\nGLScopedClip::GLScopedClip(const OutputSurface& output, vec2 xy, vec2 wh)\n{'),
    ("console/OSDWidget.cc",
     'GLScopedClip::~GLScopedClip()\n{\n\tif (origClip) {\n\t\tglScissor((*origClip)[0], (*origClip)[1], (*origClip)[2], (*origClip)[3]);\n\t} else {\n\t\tglDisable(GL_SCISSOR_TEST);\n\t}\n}\n',
     '#endif\nGLScopedClip::~GLScopedClip() = default;\n'),
    ("console/OSDWidget.cc", 'std::optional<std::array<GLint, 4>> origClip;', 'std::optional<std::array<int, 4>> origClip;'),
    ("console/OSDGUI.cc", '#include "OSDRectangle.hh"\n#include "OSDText.hh"\n', ''),
    ("console/OSDGUI.cc",
     '\t\treturn std::make_unique<OSDRectangle>(gui.display, name);',
     '\t\tthrow CommandException("OSD widgets are not supported on MSXPi");'),
    ("console/OSDGUI.cc",
     '\t\treturn std::make_unique<OSDText>(gui.display, name);',
     '\t\tthrow CommandException("OSD widgets are not supported on MSXPi");'),

    # --- MSXPi: LED "HD" do painel acende a cada acesso ao HD emulado
    ("ide/HD.cc", """	assert(!isEjected());
	file.seek(startSector * sizeof(SectorBuffer));
""", """	assert(!isEjected());
	msxpi_hd_activity();
	file.seek(startSector * sizeof(SectorBuffer));
"""),
    ("ide/HD.cc", """	assert(!isEjected());
	file.seek(sector * sizeof(buf));
""", """	assert(!isEjected());
	msxpi_hd_activity();
	file.seek(sector * sizeof(buf));
"""),
    ("ide/HD.cc", '#include "HD.hh"\n', '#include "HD.hh"\n#include "msxpi_platform.h"\n'),

]


def main():
    root = Path(sys.argv[1])
    failed = False
    for rel, old, new in PATCHES:
        p = root / rel
        text = p.read_text()
        n = text.count(old)
        if n != 1:
            print(f"patch FALHOU em {rel}: trecho encontrado {n}x:\n{old[:200]}", file=sys.stderr)
            failed = True
            continue
        p.write_text(text.replace(old, new, 1))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
