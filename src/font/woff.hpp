#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace glyphometry::sfnt {

// True when the bytes start with the WOFF signature 'wOFF'.
[[nodiscard]] bool is_woff(std::span<const std::uint8_t> bytes) noexcept;

// Rebuilds the TrueType or CFF font that a WOFF file (W3C WOFF File Format
// 1.0) holds, with glyphometry's own DEFLATE decoder. Table data keeps the
// order of the file. Every size and offset is checked before it is used and
// the result is limited to max_font_bytes. Malformed files throw
// std::runtime_error.
[[nodiscard]] std::vector<std::uint8_t> decode_woff(std::span<const std::uint8_t> file);

} // namespace glyphometry::sfnt
