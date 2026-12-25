#pragma once

#include <glyphometry/components.hpp>

#include <cstdint>
#include <vector>

namespace glyphometry {

class FontFace;

struct SubsetOptions {
    // What to keep: characters that the font maps, and glyphs by number.
    std::vector<char32_t> characters;
    std::vector<GlyphId> glyphs;

    enum class Numbering {
        // Every glyph keeps its number and the ones left out become empty.
        // Layout, color and variations go on working, for a web font. What
        // shaping takes characters apart into or puts together is kept too.
        keep,
        // The glyphs move together and tables that text layout needs are
        // left out. For a document that already names glyphs, such as a PDF.
        compact
    } numbering = Numbering::keep;

    // Also keep the glyphs that any feature of GSUB can make of the others.
    bool follow_substitutions = true;
    bool glyph_names = false; // keep the names of TrueType glyphs
};

struct FontSubset {
    std::vector<std::uint8_t> font;
    // The glyphs kept, by their numbers in the original font and sorted. The
    // position of a glyph is its new number when the numbering is compact.
    std::vector<GlyphId> glyphs;
};

// Writes a font with some of the glyphs of another. .notdef, the components
// of kept glyphs and the glyphs of their color layers are kept as well.
// Throws std::invalid_argument for a character or glyph that the font does
// not have, and std::runtime_error for damaged tables.
[[nodiscard]] FontSubset subset_font(const FontFace &face, const SubsetOptions &options);

} // namespace glyphometry
