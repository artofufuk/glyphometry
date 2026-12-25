#pragma once

#include "sfnt_reader.hpp"

#include <vector>

namespace glyphometry::sfnt {

// These mark further glyphs that the marked ones need.

// Glyphs that the lookups of GSUB can make, whatever the features and the
// text around them.
void add_substitutes(Bytes gsub, std::vector<bool> &glyphs);
// The outlines and glyphs that COLR draws.
void add_color_layers(Bytes colr, std::vector<bool> &glyphs);
// The components of composite glyphs.
void add_components(Bytes glyf, const GlyphOffsets &offsets, std::vector<bool> &glyphs);

// Where a composite glyph names its components, counted from its start.
[[nodiscard]] std::vector<std::size_t> component_fields(Bytes glyph);

} // namespace glyphometry::sfnt
