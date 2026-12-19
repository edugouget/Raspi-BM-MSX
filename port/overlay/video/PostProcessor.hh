// MSXPi: PostProcessor sem OpenGL.
// Mantem a mesma interface publica do original (usada pelos rasterizadores
// SDLRasterizer / V9990SDLRasterizer / SMSVDPSDLRasterizer e pelo AviRecorder),
// e a mesma logica de rotacao de quadros (deinterlace, deflicker, superimpose).
// A pintura entrega o quadro normalizado em 320x240 para a plataforma
// (msxpi_video_present), que escala para a tela HDMI 480x320.
#ifndef GLPOSTPROCESSOR_HH
#define GLPOSTPROCESSOR_HH

#include "RenderSettings.hh"
#include "VideoLayer.hh"

#include "EmuTime.hh"
#include "Schedulable.hh"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace openmsx {

class AviRecorder;
class CliComm;
class Deflicker;
class DeinterlacedFrame;
class Display;
class DoubledFrame;
class EventDistributor;
class FrameSource;
class MSXMotherBoard;
class OutputSurface;
class RawFrame;
class SuperImposedFrame;

class PostProcessor final : public VideoLayer, private Schedulable
{
public:
	PostProcessor(
		MSXMotherBoard& motherBoard, Display& display,
		OutputSurface& screen, const std::string& videoSource,
		unsigned maxWidth, unsigned height, bool canDoInterlace);
	~PostProcessor() override;

	// Layer
	void paint(OutputSurface& output) override;

	[[nodiscard]] std::unique_ptr<RawFrame> rotateFrames(
		std::unique_ptr<RawFrame> finishedFrame, EmuTime time);

	void setSuperimposeVideoFrame(const RawFrame* videoSource) {
		superImposeVideoFrame = videoSource;
	}
	void setSuperimposeVdpFrame(const FrameSource* vdpSource) {
		superImposeVdpFrame = vdpSource;
	}

	void setRecorder(AviRecorder* recorder_) { recorder = recorder_; }
	[[nodiscard]] bool isRecording() const { return recorder != nullptr; }

	[[nodiscard]] FrameSource* getPaintFrame() const { return paintFrame; }
	[[nodiscard]] RawFrame* getLastRawFrame() const {
		return lastFramesCount > 0 ? lastFrames[0].get() : nullptr;
	}

	void takeRawScreenShot(std::optional<unsigned> height, const std::string& filename) override;

	[[nodiscard]] CliComm& getCliComm();

private:
	void executeUntil(EmuTime time) override;

private:
	Display& display;
	RenderSettings& renderSettings;
	EventDistributor& eventDistributor;

	std::array<std::unique_ptr<RawFrame>, 4> lastFrames;
	std::unique_ptr<DeinterlacedFrame> deinterlacedFrame;
	std::unique_ptr<DoubledFrame> interlacedFrame;
	std::unique_ptr<Deflicker> deflicker;
	std::unique_ptr<SuperImposedFrame> superImposedFrame;

	FrameSource* paintFrame = nullptr;
	AviRecorder* recorder = nullptr;
	const RawFrame* superImposeVideoFrame = nullptr;
	const FrameSource* superImposeVdpFrame = nullptr;

	int lastFramesCount = 0;
	unsigned maxWidth;
	unsigned height;
	const bool canDoInterlace;
	EmuTime lastRotate;

	// buffers de trabalho para a normalizacao 320x240
	std::vector<std::array<uint32_t, 320>> lineBuf;
	std::array<const uint32_t*, 240> linePtrs{};
	// tela de 480 linhas: quadro em 640 pixels por linha
	std::vector<std::array<uint32_t, 640>> hiBuf;
	std::array<const uint32_t*, 480> hiPtrs{};
};

} // namespace openmsx

#endif
