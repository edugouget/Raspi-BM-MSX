// MSXPi: substitutos de partes do openMSX que nao existem no bare-metal.
#include "PNG.hh"
#include "MSXException.hh"

namespace openmsx::PNG {

void saveGrayscale(size_t /*width*/, std::span<const uint8_t*> /*rowPointers*/,
                   const std::string& filename)
{
	throw MSXException("Saving PNG files is not supported on MSXPi: ", filename);
}

} // namespace openmsx::PNG
