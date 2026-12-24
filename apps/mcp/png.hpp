#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace glyphometry::mcp {

// An 8-bit gray PNG of rows of pixels from the top. The pixel data is stored
// without compression. There must be width * height pixels.
std::vector<std::uint8_t> encode_gray_png(unsigned width, unsigned height, std::span<const std::uint8_t> pixels);

} // namespace glyphometry::mcp
