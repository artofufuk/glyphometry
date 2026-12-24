#pragma once

#include <array>
#include <cstdint>

namespace glyphometry::detail {

// ulUnicodeRange1 to ulUnicodeRange4 of the OS/2 table, lowest bits first.
using UnicodeRanges = std::array<std::uint32_t, 4>;

// Sets the bit of the block that holds the character, and the bit for
// characters beyond plane 0. Blocks without a bit leave the ranges unchanged.
void mark_unicode_range(UnicodeRanges &ranges, char32_t scalar);

} // namespace glyphometry::detail
