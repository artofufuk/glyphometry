#pragma once

#include "big_endian.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

// The parts of the sfnt container that every writer and checker shares.

namespace glyphometry::detail {

inline constexpr std::size_t sfnt_header_size = 12, sfnt_record_size = 16;

// head.checkSumAdjustment makes the words of a whole font add up to this.
inline constexpr std::uint32_t sfnt_checksum_target = 0xb1b0afba;

// Tables start on four byte boundaries.
constexpr std::size_t sfnt_padded(std::size_t length) { return (length + 3) & ~std::size_t{3}; }

// The sum of the big-endian words, with zeros after a partial last word.
inline std::uint32_t sfnt_checksum(std::span<const std::uint8_t> bytes) {
    std::uint32_t sum = 0;
    std::size_t i = 0;
    for (; i + 4 <= bytes.size(); i += 4)
        sum += load_u32(bytes, i);
    for (unsigned shift = 24; i < bytes.size(); ++i, shift -= 8)
        sum += std::uint32_t{bytes[i]} << shift;
    return sum;
}

// The binary search fields of the offset table for at most 4095 tables.
struct SfntSearch {
    unsigned range, selector, shift;
};

constexpr SfntSearch sfnt_search(unsigned tables) {
    const unsigned power = std::bit_floor(tables);
    return {16 * power, static_cast<unsigned>(std::bit_width(power) - 1), 16 * (tables - power)};
}

// Writes the version, table count and search fields at a position.
constexpr void store_sfnt_header(std::span<std::uint8_t> bytes, std::size_t at, std::uint32_t version,
                                 unsigned tables) {
    const auto search = sfnt_search(tables);
    store_u32(bytes, at, version);
    store_u16(bytes, at + 4, tables);
    store_u16(bytes, at + 6, search.range);
    store_u16(bytes, at + 8, search.selector);
    store_u16(bytes, at + 10, search.shift);
}

struct SfntRecord {
    std::uint32_t tag, checksum, offset, length;
};

constexpr void store_sfnt_record(std::span<std::uint8_t> bytes, std::size_t at, const SfntRecord &record) {
    store_u32(bytes, at, record.tag);
    store_u32(bytes, at + 4, record.checksum);
    store_u32(bytes, at + 8, record.offset);
    store_u32(bytes, at + 12, record.length);
}

} // namespace glyphometry::detail
