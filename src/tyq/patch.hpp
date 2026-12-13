#pragma once
#include <cstdint>
#include <span>
#include <vector>
namespace glyphometry::tyq {
// Verify canonical static TrueType SFNT table layout emitted by glyphometry,
// validate original GPOS equals expected, return a copy with only GPOS,
// directory checksum and head.checkSumAdjustment changed. Throw on error.
std::vector<std::uint8_t> replace_pairs(std::span<const std::uint8_t> sfnt,
    std::span<const std::uint8_t> expected, std::span<const std::uint8_t> replacement);
}
