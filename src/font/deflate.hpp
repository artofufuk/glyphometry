#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace glyphometry::deflate {

// Decodes a zlib stream (RFC 1950 and 1951), as WOFF 1.0 stores font tables
// and SVG documents and PNG images are compressed.
//
// The stream must produce exactly `size` bytes and match its checksum.
// Anything else, or a truncated or malformed stream, throws
// std::runtime_error. Bytes after the stream are ignored.
[[nodiscard]] std::vector<std::uint8_t> decode_zlib(std::span<const std::uint8_t> input, std::size_t size);

// Decodes a gzip member (RFC 1952) of at most `max_size` bytes, as SVG
// documents in fonts may be compressed.
[[nodiscard]] std::vector<std::uint8_t> decode_gzip(std::span<const std::uint8_t> input, std::size_t max_size);

} // namespace glyphometry::deflate
