// MSXPi: PostProcessor sem OpenGL - veja PostProcessor.hh
#include "PostProcessor.hh"

#include "AviRecorder.hh"
#include "CliComm.hh"
#include "CommandException.hh"
#include "Deflicker.hh"
#include "DeinterlacedFrame.hh"
#include "Display.hh"
#include "DoubledFrame.hh"
#include "Event.hh"
#include "EventDistributor.hh"
#include "MSXMotherBoard.hh"
#include "RawFrame.hh"
#include "Reactor.hh"
#include "SuperImposedFrame.hh"

#include "msxpi_platform.h"

#include <algorithm>
#include <cassert>

namespace openmsx {

PostProcessor::PostProcessor(
	MSXMotherBoard& motherBoard_, Display& display_,
	OutputSurface& /*screen*/, const std::string& videoSource,
	unsigned maxWidth_, unsigned height_, bool canDoInterlace_)
	: VideoLayer(motherBoard_, videoSource)
	, Schedulable(motherBoard_.getScheduler())
	, display(display_)
	, renderSettings(display_.getRenderSettings())
	, eventDistributor(motherBoard_.getReactor().getEventDistributor())
	, maxWidth(maxWidth_)
	, height(height_)
	, canDoInterlace(canDoInterlace_)
	, lastRotate(motherBoard_.getCurrentTime())
	, lineBuf(240)
{
	if (canDoInterlace) {
		deinterlacedFrame = std::make_unique<DeinterlacedFrame>();
		interlacedFrame   = std::make_unique<DoubledFrame>();
		deflicker = std::make_unique<Deflicker>(lastFrames);
		superImposedFrame = std::make_unique<SuperImposedFrame>();
	}
}

PostProcessor::~PostProcessor()
{
	if (recorder) {
		getCliComm().printWarning(
			"Video recording stopped, because you "
			"changed machine or changed a video setting "
			"during recording.");
		recorder->stop();
	}
}

CliComm& PostProcessor::getCliComm()
{
	return display.getCliComm();
}

void PostProcessor::executeUntil(EmuTime /*time*/)
{
	// insert fake end of frame event
	eventDistributor.distributeEvent(FinishFrameEvent(
		getVideoSource(), getVideoSourceSetting(), false));
}

void PostProcessor::paint(OutputSurface& /*output*/)
{
	if (!paintFrame) return;
	if (msxpi_video_hires()) {
		// 640 pixels por linha, sem reducao (WIDTH 80 nitido)
		if (hiBuf.empty()) hiBuf.resize(480);
		unsigned n = paintFrame->getHeight() == 480 ? 480 : 240;
		for (unsigned y = 0; y < n; ++y) {
			auto line = paintFrame->getLinePtr640_480(n == 480 ? y : y * 2,
			                                          std::span<uint32_t, 640>{hiBuf[y]});
			hiPtrs[y] = line.data();
		}
		msxpi_video_present_hi(hiPtrs.data(), int(n));
		return;
	}
	for (unsigned y = 0; y < 240; ++y) {
		auto line = paintFrame->getLinePtr320_240(y, std::span<uint32_t, 320>{lineBuf[y]});
		linePtrs[y] = line.data();
	}
	msxpi_video_present(linePtrs.data(), 240);
}

void PostProcessor::takeRawScreenShot(std::optional<unsigned> /*height*/, const std::string& /*filename*/)
{
	throw CommandException("Screenshots are not supported on MSXPi (no PNG support).");
}

// Igual ao original (PostProcessor.cc do openMSX), menos o upload para texturas GL.
std::unique_ptr<RawFrame> PostProcessor::rotateFrames(
	std::unique_ptr<RawFrame> finishedFrame, EmuTime time)
{
	if (renderSettings.getInterleaveBlackFrame()) {
		auto delta = time - lastRotate;
		auto middle = time + delta / 2;
		setSyncPoint(middle);
	}
	lastRotate = time;

	int numRequired = 1;
	bool doDeinterlace = false;
	bool doInterlace   = false;
	bool doDeflicker   = false;
	auto currType = finishedFrame->getField();
	if (canDoInterlace) {
		if (currType != FrameSource::FieldType::NONINTERLACED) {
			if (renderSettings.getDeinterlace()) {
				doDeinterlace = true;
				numRequired = 2;
			} else {
				doInterlace = true;
			}
		} else if (renderSettings.getDeflicker()) {
			doDeflicker = true;
			numRequired = 4;
		}
	}

	int recycleIdx = (lastFramesCount < numRequired)
		? lastFramesCount++
		: (numRequired - 1);
	assert(recycleIdx < 4);
	auto recycleFrame = std::move(lastFrames[recycleIdx]);

	std::move_backward(&lastFrames[0], &lastFrames[recycleIdx],
	                   &lastFrames[recycleIdx + 1]);
	lastFrames[0] = std::move(finishedFrame);

	if (lastFramesCount >= numRequired) {
		lastFramesCount = numRequired;
	} else {
		doDeinterlace = false;
		doInterlace   = false;
		doDeflicker   = false;
	}

	if (doDeinterlace) {
		if (currType == FrameSource::FieldType::ODD) {
			deinterlacedFrame->init(lastFrames[1].get(), lastFrames[0].get());
		} else {
			deinterlacedFrame->init(lastFrames[0].get(), lastFrames[1].get());
		}
		paintFrame = deinterlacedFrame.get();
	} else if (doInterlace) {
		interlacedFrame->init(
			lastFrames[0].get(),
			(currType == FrameSource::FieldType::ODD) ? 1 : 0);
		paintFrame = interlacedFrame.get();
	} else if (doDeflicker) {
		deflicker->init();
		paintFrame = deflicker.get();
	} else {
		paintFrame = lastFrames[0].get();
	}
	if (superImposeVdpFrame) {
		superImposedFrame->init(paintFrame, superImposeVdpFrame);
		paintFrame = superImposedFrame.get();
	}

	if (recorder && needRecord()) {
		try {
			recorder->addImage(paintFrame, time);
		} catch (MSXException& e) {
			getCliComm().printWarning(
				"Recording stopped with error: ", e.getMessage());
			recorder->stop();
		}
	}

	std::unique_ptr<RawFrame> reuseFrame = [&] {
		if (canDoInterlace) {
			if (!recycleFrame) [[unlikely]] {
				recycleFrame = std::make_unique<RawFrame>(maxWidth, height);
			}
			return std::move(recycleFrame);
		} else {
			return std::move(lastFrames[0]);
		}
	}();
	return reuseFrame;
}

} // namespace openmsx
