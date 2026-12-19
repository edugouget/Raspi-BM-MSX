// MSXPi: VideoSystem bare-metal - veja SDLVideoSystem.hh
#include "SDLVideoSystem.hh"

#include "CommandException.hh"
#include "Display.hh"
#include "MSXMotherBoard.hh"
#include "OutputSurface.hh"
#include "PostProcessor.hh"
#include "Reactor.hh"
#include "SDLRasterizer.hh"
#include "SMSVDP.hh"
#include "SMSVDPSDLRasterizer.hh"
#include "V9990.hh"
#include "V9990SDLRasterizer.hh"
#include "VDP.hh"

#include "msxpi_platform.h"

namespace openmsx {

// Superficie logica 320x240 (resolucao normalizada do MSX) exibida em 480x320.
class BareOutputSurface final : public OutputSurface
{
public:
	BareOutputSurface() { calculateViewPort({320, 240}, {480, 320}); }
	void saveScreenshot(const std::string& /*filename*/) override {
		throw CommandException("Screenshots are not supported on MSXPi.");
	}
};

SDLVideoSystem::SDLVideoSystem(Reactor& reactor_)
	: reactor(reactor_)
	, display(reactor.getDisplay())
	, screen(std::make_unique<BareOutputSurface>())
{
}

SDLVideoSystem::~SDLVideoSystem() = default;

std::unique_ptr<Rasterizer> SDLVideoSystem::createRasterizer(VDP& vdp)
{
	std::string videoSource = (vdp.getName() == "VDP") ? "MSX" : vdp.getName();
	auto& motherBoard = vdp.getMotherBoard();
	return std::make_unique<SDLRasterizer>(
		vdp, display,
		std::make_unique<PostProcessor>(
			motherBoard, display, *screen, videoSource, 640, 240, true));
}

std::unique_ptr<V9990Rasterizer> SDLVideoSystem::createV9990Rasterizer(V9990& vdp)
{
	std::string videoSource = (vdp.getName() == "Sunrise GFX9000") ? "GFX9000" : vdp.getName();
	auto& motherBoard = vdp.getMotherBoard();
	return std::make_unique<V9990SDLRasterizer>(
		vdp, display,
		std::make_unique<PostProcessor>(
			motherBoard, display, *screen, videoSource, 1280, 240, true));
}

std::unique_ptr<SMSVDPRasterizer> SDLVideoSystem::createSMSVDPRasterizer(SMSVDP& vdp)
{
	auto& motherBoard = vdp.getMotherBoard();
	return std::make_unique<SMSVDPSDLRasterizer>(
		vdp, display,
		std::make_unique<PostProcessor>(
			motherBoard, display, *screen,
			std::string(SMSVDP::VIDEO_SOURCE), 320, 240, false));
}

void SDLVideoSystem::flush()
{
	msxpi_video_flush();
}

void SDLVideoSystem::takeScreenShot(const std::string& filename, bool /*withOsd*/)
{
	screen->saveScreenshot(filename);
}

std::optional<gl::vec2> SDLVideoSystem::getMsxPixelSize()
{
	return gl::vec2(1.5f, 4.0f / 3.0f);
}

OutputSurface* SDLVideoSystem::getOutputSurface()
{
	return screen.get();
}

void SDLVideoSystem::repaint()
{
	display.repaintImpl();
}

} // namespace openmsx
