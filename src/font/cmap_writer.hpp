#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace glyphometry::detail {

struct CharacterMapping {
    std::uint32_t character, glyph;
};
struct SequenceMapping {
    std::uint32_t character, selector, glyph;
};

// A cmap table with formats 4 and 12, and format 14 when there are variation
// sequences. The mappings are sorted by character, the sequences by selector
// and then by character. Format 4 is left out when it cannot hold them.
[[nodiscard]] std::vector<std::uint8_t> write_cmap(std::span<const CharacterMapping> characters,
                                                   std::span<const SequenceMapping> sequences = {});

} // namespace glyphometry::detail
