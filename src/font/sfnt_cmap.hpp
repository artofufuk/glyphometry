#pragma once

#include "sfnt_reader.hpp"
#include <glyphometry/font.hpp>

namespace glyphometry::sfnt {
std::map<Mapping, GlyphId> read_cmap(Bytes cmap, unsigned glyph_count);
}
