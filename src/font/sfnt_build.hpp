#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace glyphometry::sfnt {

struct TableBytes {
    std::uint32_t tag;
    std::span<const std::uint8_t> data;
};

// Puts tables together into a single font: the directory sorted by tag, table
// data in the order given and padded to four bytes, new checksums and a new
// head.checkSumAdjustment. Throws when the font would pass max_font_bytes.
[[nodiscard]] std::vector<std::uint8_t> build_sfnt(std::uint32_t flavor, std::vector<TableBytes> tables);

} // namespace glyphometry::sfnt
