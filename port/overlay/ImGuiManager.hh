// MSXPi: stub do ImGuiManager. Nao ha interface ImGui no bare-metal (a
// interface do MSXPi e feita em LVGL, fora do openMSX). O Reactor ainda cria
// um objeto deste tipo e o Display guarda a posicao de janela aqui.
#ifndef IMGUIMANAGER_HH
#define IMGUIMANAGER_HH

#include "Shortcuts.hh"
#include "gl_vec.hh"

namespace openmsx {

class Reactor;

class ImGuiManager
{
public:
	explicit ImGuiManager(Reactor&) {}
	void storeWindowPosition(gl::ivec2 pos) { windowPos = pos; }
	[[nodiscard]] gl::ivec2 retrieveWindowPosition() const { return windowPos; }

private:
	gl::ivec2 windowPos{0, 0};
};

} // namespace openmsx

#endif
