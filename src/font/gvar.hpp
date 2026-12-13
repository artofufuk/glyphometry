#pragma once

#include "sfnt_reader.hpp"
#include <glyphometry/variable.hpp>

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
    // Explicit references are needed to replay sparse interpolation after
    // scaling the tuple. An empty list denotes a dense tuple.
    std::vector<unsigned> references;
    bool private_points{};
};

// Coordinates are signed F2DOT14 ticks. Only active axes are stored.
struct GridRegion {
    unsigned axis;
    int start, peak, end;
};

struct GridTuple {
    std::vector<GridRegion> axes;
    std::vector<FixedPoint> deltas;
    std::vector<unsigned> references;
    bool private_points{};
};

// Reusable across calls, private to one drawing operation. The callback
// receives borrowed spans valid only until it returns, a 16.16 scalar,
// and unscaled deltas including the four phantom points.
struct GridScratch {
    std::vector<unsigned> shared, local;
    std::vector<FixedPoint> deltas;
};

using GridConsumer = void (*)(void *, std::int64_t scalar, std::span<const unsigned> references,
                              std::span<const FixedPoint> deltas);

[[nodiscard]] Rational tuple_scalar(std::span<const TupleAxis> support, std::span<const Rational> normalized);

[[nodiscard]] Rational sampled_scalar(std::span<const TupleAxis> support, std::span<const Rational> normalized,
                                       OutlinePrecision precision);
void sampled_deltas(const VariationTuple &tuple, const Rational &scalar, std::span<const Point> base,
                    std::span<const unsigned> ends, OutlinePrecision precision, std::vector<Point> &deltas);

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
    [[nodiscard]] std::vector<GridTuple> decode_grid(unsigned gid, std::size_t points,
                                                     std::span<const unsigned> ends, bool composite,
                                                     std::size_t &remaining) const;
    void decode_at(unsigned gid, std::size_t points, std::span<const unsigned> ends, bool composite,
                   std::size_t &remaining, std::span<const std::int16_t> location,
                   GridScratch &scratch, void *context, GridConsumer consume) const;

private:
    unsigned axes_;
    Bytes peaks_, glyphs_;
    GlyphOffsets offsets_;
};

} // namespace glyphometry::sfnt
