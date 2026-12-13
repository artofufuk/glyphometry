#pragma once

#include "glyf.hpp"
#include "gvar.hpp"

namespace glyphometry {
namespace sfnt {

struct Program {
    int origin_shift{};
    bool hvar{};
    sfnt::SimpleGlyph simple;
    std::vector<sfnt::Component> components;
    std::vector<Program> children;
    std::vector<sfnt::VariationTuple> tuples;
};

struct Domain {
    int lo, hi;

    void validate(const Rational &x) const {
        if (x < lo || x > hi)
            throw std::invalid_argument("Coordinate outside the normalized axis range");
    }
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
