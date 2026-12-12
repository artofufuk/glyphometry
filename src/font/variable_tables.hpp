#pragma once

#include "sfnt_reader.hpp"
#include <glyphometry/font.hpp>

namespace glyphometry::sfnt {

// Non-owning table views. The VariableFont retains the original Font.
struct VariableTables {
    Bytes fvar, gvar, glyf;
    std::optional<Bytes> avar, hvar;
    std::span<const std::uint32_t> offsets;
    std::span<const std::int16_t> bearings;
};

struct VariableReader {
    static VariableTables open(const Font &font);
};

} // namespace glyphometry::sfnt
