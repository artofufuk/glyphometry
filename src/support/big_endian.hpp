#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Big-endian integers as sfnt tables and the signed records store them. The
// caller checks that the bytes at a position exist.

namespace glyphometry::detail {

constexpr std::uint16_t load_u16(std::span<const std::uint8_t> bytes, std::size_t at) {
    return static_cast<std::uint16_t>((bytes[at] << 8) | bytes[at + 1]);
}

constexpr std::uint32_t load_u32(std::span<const std::uint8_t> bytes, std::size_t at) {
    return (std::uint32_t{load_u16(bytes, at)} << 16) | load_u16(bytes, at + 2);
}

// The stores and appends keep the low bits of a wider value.
constexpr void store_u16(std::span<std::uint8_t> bytes, std::size_t at, std::uint32_t value) {
    bytes[at] = static_cast<std::uint8_t>(value >> 8);
    bytes[at + 1] = static_cast<std::uint8_t>(value);
}

constexpr void store_u32(std::span<std::uint8_t> bytes, std::size_t at, std::uint32_t value) {
    store_u16(bytes, at, value >> 16);
    store_u16(bytes, at + 2, value);
}

inline void append_u16(std::vector<std::uint8_t> &out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value));
}

inline void append_u32(std::vector<std::uint8_t> &out, std::uint32_t value) {
    append_u16(out, value >> 16);
    append_u16(out, value);
}

} // namespace glyphometry::detail
