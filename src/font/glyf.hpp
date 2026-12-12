#pragma once

#include "sfnt_reader.hpp"
#include <glyphometry/font.hpp>

namespace glyphometry::sfnt {

struct SimpleGlyph {
    std::vector<Point> points;
    std::vector<std::uint8_t> flags;
    std::vector<unsigned> ends;
};

struct Component {
    GlyphId id;
    std::uint16_t flags;
    Affine transform;
    Point encoded_offset;
    unsigned parent_point{}, child_point{};

    [[nodiscard]] Affine placed(const Point &delta = {}) const;
};

SimpleGlyph read_simple(Bytes glyph, unsigned count, std::size_t &expanded_points);
void append_contours(const SimpleGlyph &glyph, std::vector<Contour> &out, bool keep_zero_lines);
Component read_component(Cursor &cursor);

} // namespace glyphometry::sfnt
