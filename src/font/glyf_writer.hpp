#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace glyphometry::detail {

struct GlyfPoint {
    std::int32_t x = 0, y = 0;
    bool on_curve = false;
};

struct SimpleGlyph {
    std::vector<std::uint16_t> ends; // last point of each contour
    std::vector<GlyfPoint> points;
    std::array<std::int16_t, 4> box{}; // xMin, yMin, xMax, yMax
    std::span<const std::uint8_t> instructions;
    bool overlap = false; // sets OVERLAP_SIMPLE on the first point
};

// Appends the glyf description of a simple glyph: one byte coordinates where
// they fit and repeated flags for runs of at least shortest_run equal ones. A
// run of two takes the same room either way. Returns false, with out in an
// unspecified state, when a step between points does not fit in 16 bits.
[[nodiscard]] bool append_simple_glyph(std::vector<std::uint8_t> &out, const SimpleGlyph &glyph,
                                       std::size_t shortest_run);

} // namespace glyphometry::detail
