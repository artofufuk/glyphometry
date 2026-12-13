#pragma once

#include "sfnt_reader.hpp"
#include <glyphometry/variable.hpp>

namespace glyphometry::sfnt {

template <typename P> struct SimpleOutline {
    std::vector<P> points;
    std::vector<std::uint8_t> flags;
    std::vector<unsigned> ends;
};

using SimpleGlyph = SimpleOutline<Point>;
using GridOutline = SimpleOutline<FixedPoint>;
struct Component {
    GlyphId id;
    std::uint16_t flags;
    Affine transform;
    Point encoded_offset;
    unsigned parent_point{}, child_point{};

    [[nodiscard]] Affine placed(const Point &delta = {}) const;
};

SimpleGlyph read_simple(Bytes glyph, unsigned count, std::size_t &expanded_points);
GridOutline read_grid(Bytes glyph, unsigned count, std::size_t &expanded_points);
void append_contours(const SimpleGlyph &glyph, std::vector<Contour> &out, bool keep_zero_lines);
Component read_component(Cursor &cursor);

} // namespace glyphometry::sfnt
