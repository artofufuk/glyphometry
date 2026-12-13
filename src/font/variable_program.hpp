#pragma once

#include "glyf.hpp"
#include "gvar.hpp"

namespace glyphometry {
struct FixedDrawing;
namespace sfnt {

template <class Outline, class Tuple, class Part> struct GlyphProgram {
    int origin_shift{};
    bool hvar{};
    Outline simple;
    std::vector<Part> components;
    std::vector<GlyphProgram> children;
    std::vector<Tuple> tuples;
};

using Program = GlyphProgram<SimpleGlyph, VariationTuple, Component>;
using GridProgram = GlyphProgram<GridOutline, GridTuple, GridComponent>;
FixedDrawing draw_grid(GridProgram &program, std::span<const std::int16_t> ticks, unsigned ppem_scale);

struct Domain {
    int lo, hi;

    void validate(const Rational &x) const {
        if (x < lo || x > hi)
            throw std::invalid_argument("Coordinate outside the normalized axis range");
    }
};

struct GridGlyph {
    GlyphId id;
    unsigned upem;
    std::vector<Domain> domains;
    GridProgram root;
};

} // namespace sfnt

struct VariableGlyph::Impl {
    GlyphId id;
    unsigned upem;
    std::vector<sfnt::Domain> domains;
    sfnt::Program root;
    std::size_t point_count, work;
};

} // namespace glyphometry
