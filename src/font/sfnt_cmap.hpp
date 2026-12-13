#pragma once

#include "sfnt_reader.hpp"
#include <glyphometry/font.hpp>

namespace glyphometry::sfnt {

// Base subtables enumerate disjoint scalar ranges in increasing order.
// A range increments the glyph ID, repeats it (format 13), or indexes a
// dense array with zero entries for missing mappings (format 4).
struct CmapIndex {
    enum class Kind : std::uint8_t { sequential, constant, indexed };
    struct Range {
        std::uint32_t first, last;
        GlyphId start;
        Kind kind;
    };
    std::vector<Range> ranges;
    std::vector<GlyphId> glyphs;
    std::map<std::pair<std::uint32_t, std::uint32_t>, GlyphId> sequences;

    [[nodiscard]] GlyphId at(const Range &range, std::uint32_t cp) const noexcept {
        if (range.kind == Kind::constant)
            return range.start;
        const auto offset = range.start + cp - range.first;
        return range.kind == Kind::indexed ? glyphs[offset] : static_cast<GlyphId>(offset);
    }

    [[nodiscard]] std::optional<GlyphId> lookup(std::uint32_t scalar) const noexcept;
    [[nodiscard]] std::map<Mapping, GlyphId> materialize() const;
};

CmapIndex index_cmap(Bytes cmap, unsigned glyph_count);
std::map<Mapping, GlyphId> read_cmap(Bytes cmap, unsigned glyph_count);

} // namespace glyphometry::sfnt
