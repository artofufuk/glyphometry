#pragma once

#include "glyf.hpp"
#include "gvar.hpp"

namespace glyphometry {
namespace sfnt {

template <class Outline, class Tuple> struct GlyphProgram {
    int origin_shift{};
    bool hvar{};
    Outline simple;
    std::vector<sfnt::Component> components;
    std::vector<GlyphProgram> children;
    std::vector<Tuple> tuples;
};

using Program = GlyphProgram<SimpleGlyph, VariationTuple>;
using GridProgram = GlyphProgram<GridOutline, GridTuple>;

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
