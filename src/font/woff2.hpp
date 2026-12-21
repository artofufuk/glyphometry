#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace glyphometry::sfnt {

// True when the bytes start with the WOFF2 signature 'wOF2'.
[[nodiscard]] bool is_woff2(std::span<const std::uint8_t> bytes) noexcept;

// Rebuilds the TrueType or CFF font, or the font collection, that a WOFF2
// file (W3C WOFF File Format 2.0) holds: the tables are decompressed with
// glyphometry's own Brotli decoder, and transformed glyf, loca and hmtx
// tables are reconstructed. Every size, offset and count is checked before
// it is used, and the result is limited to max_font_bytes. Malformed files
// throw std::runtime_error, unsupported transforms throw Unsupported.
[[nodiscard]] std::vector<std::uint8_t> decode_woff2(std::span<const std::uint8_t> file);

} // namespace glyphometry::sfnt
