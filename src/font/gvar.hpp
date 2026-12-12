#pragma once

#include "sfnt_reader.hpp"
#include <glyphometry/geometry.hpp>

namespace glyphometry::sfnt {

struct TupleAxis {
    Rational start{}, peak{}, end{};

    [[nodiscard]] bool inactive() const {
        return peak == 0 || start > peak || peak > end || (start < 0 && end > 0);
    }
};

struct VariationTuple {
    std::vector<TupleAxis> support;
    std::vector<Point> deltas;
};

[[nodiscard]] Rational tuple_scalar(std::span<const TupleAxis> support, std::span<const Rational> normalized);

// The enclosing font owns the table bytes. Keep encoded shared coordinates
// until a glyph actually references them.
class Gvar {
public:
    Gvar(Bytes table, unsigned axes, unsigned glyph_count);

    // base contains stored simple points (before implied points) or one
    // offset per component. Only simple glyphs have inclusive contour ends.
    // Each dense delta vector appends the four phantom points.
    [[nodiscard]] std::vector<VariationTuple> decode(unsigned gid, std::span<const Point> base,
                                                      std::span<const unsigned> ends, bool composite,
                                                      std::size_t &remaining) const;

private:
    unsigned axes_;
    Bytes peaks_, glyphs_;
    std::vector<std::uint32_t> offsets_;
};

} // namespace glyphometry::sfnt
