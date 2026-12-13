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

// Component matrices are stored as signed F2DOT14, offsets as design
// units. Only the rational outline reader needs to convert either.
struct GridComponent {
    GlyphId id{};
    std::uint16_t flags{};
    unsigned parent{}, child{};
    FixedPoint offset{};
    int xx{16384}, xy{}, yx{}, yy{16384};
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
GridOutline read_grid(Bytes glyph, unsigned count, std::size_t &expanded_points);
// Reuse the destination's buffers. A failed read leaves no usable outline.
void read_grid_into(Bytes glyph, unsigned count, std::size_t &expanded_points, GridOutline &out);
void append_contours(const SimpleGlyph &glyph, std::vector<Contour> &out, bool keep_zero_lines);
Component read_component(Cursor &cursor);
GridComponent read_grid_component(Cursor &cursor);

} // namespace glyphometry::sfnt
