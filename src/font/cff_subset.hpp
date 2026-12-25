#pragma once

#include "sfnt_reader.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace glyphometry::detail {

// The glyphs of a font that is made smaller. A glyph without a source keeps
// its place and becomes empty.
struct GlyphPlan {
    static constexpr std::uint32_t empty = 0xFFFFFFFF;
    std::vector<std::uint32_t> sources; // by new glyph id

    [[nodiscard]] std::size_t size() const { return sources.size(); }
};

// Writes a CFF or CFF2 table with the glyphs of a plan. Subroutines that no
// glyph calls any more become empty, so that calls keep their numbers.
[[nodiscard]] std::vector<std::uint8_t> subset_cff(sfnt::Bytes table, const GlyphPlan &plan, unsigned upem,
                                                   std::size_t glyph_count);
[[nodiscard]] std::vector<std::uint8_t> subset_cff2(sfnt::Bytes table, const GlyphPlan &plan, unsigned upem,
                                                    std::size_t glyph_count, unsigned axes);

} // namespace glyphometry::detail
