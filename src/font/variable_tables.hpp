#pragma once

#include "sfnt_reader.hpp"
#include <glyphometry/font.hpp>

#include <string_view>

namespace glyphometry::sfnt {

struct Bearings {
    Bytes bytes{};
    unsigned metrics{}, count{};
    std::size_t size() const { return count; }
    std::int16_t operator[](std::size_t id) const {
        return bytes.i16(id < metrics ? 4 * id + 2 : 2 * (metrics + id));
    }
};

// Non-owning table views. The reader retains the source bytes.
struct VariableTables {
    Bytes fvar, gvar, glyf;
    std::optional<Bytes> avar, hvar;
    GlyphOffsets offsets;
    Bearings bearings;
};

struct VariableReader {
    static std::optional<Bytes> table(const Font &font, std::string_view tag);
    static VariableTables open(const Font &font);
    static VariableTables open(const FontFace &face);
};

} // namespace glyphometry::sfnt
