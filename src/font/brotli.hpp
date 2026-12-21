#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace glyphometry::brotli {

// Decodes a complete Brotli stream (RFC 7932), as WOFF2 stores font tables.
//
// The decoder is written from the format specification and needs no other
// library. Every length, code and distance is checked before it is used. A
// malformed or truncated stream, or one that would produce more than
// `max_output` bytes, throws std::runtime_error, so a hostile stream can
// neither read outside its input nor grow without bound. The input must hold
// exactly one stream: non-zero padding or bytes after it are errors.
[[nodiscard]] std::vector<std::uint8_t> decode(std::span<const std::uint8_t> input, std::size_t max_output);

// The static dictionary (RFC 7932, Appendix A), exposed for tests.
[[nodiscard]] std::span<const std::uint8_t> dictionary() noexcept;

} // namespace glyphometry::brotli
