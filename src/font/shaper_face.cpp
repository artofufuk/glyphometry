// Shaper's FontFace constructor, apart from the shaping code so that the
// shaper itself needs only the layout reader.
#include <glyphometry/font.hpp>
#include <glyphometry/shaper.hpp>

#include <memory>
#include <stdexcept>

namespace glyphometry {
namespace {
Shaper::Tables face_tables(const FontFace &face) {
    Shaper::Tables t;
    const auto span = [&](std::string_view tag) {
        const auto table = face.table(tag);
        return table ? *table : std::span<const std::uint8_t>{};
    };
    t.gsub = span("GSUB");
    t.gpos = span("GPOS");
    t.gdef = span("GDEF");
    auto coverage = std::make_shared<FontCoverage>(face.coverage());
    t.cmap = [coverage](std::uint32_t c) { return coverage->glyph_id(c); };
    auto keep = std::make_shared<FontFace>(face);
    t.advance = [keep](GlyphId g) {
        // A damaged GSUB can name glyphs that the font does not have.
        if (g >= keep->glyph_count())
            throw std::runtime_error("shaping stopped: a glyph is outside the font");
        return keep->default_advance(g);
    };
    return t;
}
} // namespace

Shaper::Shaper(const FontFace &face) : Shaper(face_tables(face)) {}

} // namespace glyphometry
