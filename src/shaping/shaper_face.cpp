// Shaper's FontFace constructor, apart from the shaping code so that the
// shaper itself needs only the layout reader.
#include <glyphometry/font.hpp>
#include <glyphometry/shaper.hpp>

#include <memory>
#include <stdexcept>

namespace glyphometry {
namespace {
Shaper::Tables face_tables(const FontFace &face, const AxisLocation &location) {
    Shaper::Tables t;
    const auto span = [&](std::string_view tag) {
        const auto table = face.table(tag);
        return table ? *table : std::span<const std::uint8_t>{};
    };
    t.gsub = span("GSUB");
    t.gpos = span("GPOS");
    t.gdef = span("GDEF");
    t.kern = span("kern");
    t.morx = span("morx");
    t.kerx = span("kerx");
    t.ankr = span("ankr");
    auto coverage = std::make_shared<FontCoverage>(face.coverage());
    t.cmap = [coverage](std::uint32_t c) { return coverage->glyph_id(c); };
    t.variant = [coverage](std::uint32_t c, std::uint32_t selector) { return coverage->glyph_id(c, selector); };
    t.units_per_em = face.units_per_em();
    // A damaged GSUB can name glyphs that the font does not have.
    const auto checked = [count = face.glyph_count()](GlyphId g) {
        if (g >= count)
            throw std::runtime_error("shaping stopped: a glyph is outside the font");
        return g;
    };
    auto metrics = std::make_shared<GlyphMetrics>(face, location);
    t.location = metrics->normalized();
    t.advance = [=](GlyphId g) { return metrics->advance(checked(g)); };
    t.vertical_advance = [=](GlyphId g) { return metrics->vertical_advance(checked(g)); };
    t.vertical_origin = [=](GlyphId g) { return metrics->vertical_origin(checked(g)); };
    t.box = [=](GlyphId g) { return metrics->box(checked(g)); };
    return t;
}
} // namespace

Shaper::Shaper(const FontFace &face, const AxisLocation &location) : Shaper(face_tables(face, location)) {}

} // namespace glyphometry
