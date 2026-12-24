#include "png.hpp"

#include "big_endian.hpp"
#include "crc32.hpp"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string_view>

namespace glyphometry::mcp {
namespace {

using Bytes = std::vector<std::uint8_t>;

void append(Bytes &out, std::span<const std::uint8_t> bytes) { out.insert(out.end(), bytes.begin(), bytes.end()); }

void append_chunk(Bytes &out, std::string_view type, std::span<const std::uint8_t> data) {
    Bytes checked(type.begin(), type.end());
    append(checked, data);
    detail::append_u32(out, static_cast<std::uint32_t>(data.size()));
    append(out, checked);
    detail::append_u32(out, detail::crc32(checked));
}

std::uint32_t adler32(std::span<const std::uint8_t> bytes) {
    std::uint32_t low = 1, high = 0;
    for (const auto byte : bytes) {
        low = (low + byte) % 65521;
        high = (high + low) % 65521;
    }
    return high << 16 | low;
}

// A zlib stream of stored blocks.
Bytes store(std::span<const std::uint8_t> data) {
    constexpr std::size_t block_limit = 65535;
    Bytes out{0x78, 0x01};
    out.reserve(data.size() + 6 + (data.size() / block_limit + 1) * 5);
    for (std::size_t at = 0; at < data.size();) {
        const std::size_t size = std::min(block_limit, data.size() - at);
        const auto low = static_cast<std::uint8_t>(size & 0xff), high = static_cast<std::uint8_t>(size >> 8);
        const bool last = at + size == data.size();
        append(out, Bytes{static_cast<std::uint8_t>(last), low, high, static_cast<std::uint8_t>(~low),
                          static_cast<std::uint8_t>(~high)});
        append(out, data.subspan(at, size));
        at += size;
    }
    detail::append_u32(out, adler32(data));
    return out;
}

} // namespace

std::vector<std::uint8_t> encode_gray_png(unsigned width, unsigned height, std::span<const std::uint8_t> pixels) {
    if (width == 0 || height == 0 || pixels.size() != static_cast<std::size_t>(width) * height)
        throw std::invalid_argument("PNG size does not match its pixels");

    // Every row starts with its filter type, 0 for none.
    Bytes rows;
    rows.reserve(pixels.size() + height);
    for (std::size_t row = 0; row < height; ++row) {
        rows.push_back(0);
        append(rows, pixels.subspan(row * width, width));
    }

    Bytes header;
    detail::append_u32(header, width);
    detail::append_u32(header, height);
    // 8 bits per sample, gray, default compression and filter, not interlaced.
    append(header, Bytes{8, 0, 0, 0, 0});

    Bytes png{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    append_chunk(png, "IHDR", header);
    append_chunk(png, "IDAT", store(rows));
    append_chunk(png, "IEND", {});
    return png;
}

} // namespace glyphometry::mcp
