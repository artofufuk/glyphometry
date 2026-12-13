#pragma once

#include "sfnt_reader.hpp"
#include <glyphometry/font.hpp>

namespace glyphometry::sfnt {

struct Bearings {
    Bytes bytes{};
    unsigned metrics{}, count{};
    std::size_t size() const { return count; }
    std::int16_t operator[](std::size_t id) const {
        return bytes.i16(id < metrics ? 4 * id + 2 : 2 * (metrics + id));
    }
};

// Non-owning table views. The VariableFont retains the original Font.
struct VariableTables {
    Bytes fvar, gvar, glyf;
    std::optional<Bytes> avar, hvar;
    GlyphOffsets offsets;
    Bearings bearings;
};

struct VariableReader {
    static VariableTables open(const Font &font);
};

} // namespace glyphometry::sfnt
