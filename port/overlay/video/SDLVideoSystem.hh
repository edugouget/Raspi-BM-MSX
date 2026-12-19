// MSXPi: VideoSystem bare-metal. Mantem o nome SDLVideoSystem para que o
// RendererFactory do openMSX continue funcionando sem alteracoes (renderer
// "SDLGL-PP"), mas nao usa SDL nem OpenGL: os rasterizadores por software do
// openMSX geram RawFrames e o PostProcessor (overlay) os entrega para a tela.
#ifndef SDLVIDEOSYSTEM_HH
#define SDLVIDEOSYSTEM_HH

#include "VideoSystem.hh"
#include "gl_vec.hh"

#include "components.hh"

#include <memory>

namespace openmsx {

class Display;
class Reactor;
class BareOutputSurface;

class SDLVideoSystem final : public VideoSystem
{
public:
	explicit SDLVideoSystem(Reactor& reactor);
	~SDLVideoSystem() override;

	[[nodiscard]] std::unique_ptr<Rasterizer> createRasterizer(VDP& vdp) override;
	[[nodiscard]] std::unique_ptr<V9990Rasterizer> createV9990Rasterizer(V9990& vdp) override;
	[[nodiscard]] std::unique_ptr<SMSVDPRasterizer> createSMSVDPRasterizer(SMSVDP& vdp) override;
#if COMPONENT_LASERDISC
	std::unique_ptr<LDRasterizer> createLDRasterizer(LaserdiscPlayer& ld) override;
#endif
	void flush() override;
	void takeScreenShot(const std::string& filename, bool withOsd) override;
	void updateWindowTitle() override {}
	[[nodiscard]] std::optional<gl::ivec2> getMouseCoord() override { return {}; }
	[[nodiscard]] std::optional<gl::vec2> getMsxPixelSize() override;
	[[nodiscard]] OutputSurface* getOutputSurface() override;
	void showCursor(Cursor) override {}
	void updateCursor() override {}
	[[nodiscard]] bool getCursorEnabled() override { return false; }
	[[nodiscard]] std::string getClipboardText() override { return {}; }
	void setClipboardText(zstring_view) override {}
	[[nodiscard]] std::optional<gl::ivec2> getWindowPosition() override { return gl::ivec2{0, 0}; }
	void setWindowPosition(gl::ivec2) override {}
	void repaint() override;

private:
	Reactor& reactor;
	Display& display;
	std::unique_ptr<BareOutputSurface> screen;
};

} // namespace openmsx

#endif
