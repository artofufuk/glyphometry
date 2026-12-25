#include <glyphometry/color.hpp>
#include <glyphometry/font.hpp>
#include <algorithm>
#include <array>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0 || size > 65536) return 0;
    try {
        const glyphometry::Font font{std::span<const std::uint8_t>(data, size)};
        // Always exercise both initial GIDs; probe a third from the trailing byte.
        for (const auto index : std::array<std::size_t,3>{0, 1, data[size-1]}) {
            if (index < font.glyph_count()) {
                try { (void)font.sourced_outline(static_cast<glyphometry::GlyphId>(index)); }
                catch (const std::runtime_error&) { /* unsupported or rejected glyph */ }
            }
        }
    } catch (const std::runtime_error&) { /* unsupported or malformed sfnt */ }
    try {
        const glyphometry::FontFace face{std::span<const std::uint8_t>(data, size)};
        const glyphometry::ColorFont colors{face};
        const auto glyph = static_cast<glyphometry::GlyphId>(data[size-1] % std::max(face.glyph_count(), 1u));
        (void)colors.paint(glyph);
        (void)colors.picture(glyph, data[size-1]);
        (void)colors.svg(glyph);
    } catch (const std::runtime_error&) { /* no such tables, or malformed ones */ }
    return 0;
}
