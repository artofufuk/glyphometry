#pragma once

#include "sfnt_reader.hpp"
#include <glyphometry/font.hpp>

namespace glyphometry::sfnt {

// Base subtables enumerate disjoint scalar ranges in increasing order.
// A range either increments the glyph ID or repeats it (format 13).
struct CmapIndex {
    struct Range {
        std::uint32_t first, last;
        GlyphId start;
        bool constant;
    };
    std::vector<Range> ranges;
    std::map<std::pair<std::uint32_t, std::uint32_t>, GlyphId> sequences;

    [[nodiscard]] std::optional<GlyphId> lookup(std::uint32_t scalar) const noexcept;
    [[nodiscard]] std::map<Mapping, GlyphId> materialize() const;
};

CmapIndex index_cmap(Bytes cmap, unsigned glyph_count);
std::map<Mapping, GlyphId> read_cmap(Bytes cmap, unsigned glyph_count);

} // namespace glyphometry::sfnt
