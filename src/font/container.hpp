#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace glyphometry::sfnt {

// Font files that wrap an sfnt: WOFF 1.0, WOFF 2.0 and Mac data fork
// suitcases. The first 12 bytes tell them apart.
[[nodiscard]] bool is_wrapped(std::span<const std::uint8_t> bytes) noexcept;

// Returns the font or font collection inside a wrapped file.
[[nodiscard]] std::vector<std::uint8_t> unwrap(std::span<const std::uint8_t> file);

} // namespace glyphometry::sfnt
