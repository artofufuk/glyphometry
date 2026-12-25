// Shapes a few runs with the layout tables of an arbitrary font.
#include <glyphometry/font.hpp>
#include <glyphometry/shaper.hpp>

#include <algorithm>
#include <stdexcept>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size) {
    if (size < 24 || size > 65536)
        return 0;
    try {
        const glyphometry::FontFace face{std::span<const std::uint8_t>(data, size)};
        const glyphometry::Shaper shaper{face};
        (void)shaper.shape(U"office AV fi 1/2");
        // The last bytes pick glyphs from the whole font.
        std::vector<glyphometry::GlyphId> glyphs;
        for (std::size_t at = size - 24; at < size; at += 2)
            glyphs.push_back(static_cast<glyphometry::GlyphId>((data[at] << 8 | data[at + 1]) %
                                                               std::max(face.glyph_count(), 1u)));
        glyphometry::ShapeOptions options;
        for (const auto *tag : {"dlig", "salt", "aalt", "ss01", "frac", "smcp", "case"})
            options.features.emplace_back(tag);
        options.alternate = data[size - 1] % 4;
        (void)shaper.shape_glyphs(glyphs, options);
    } catch (const std::runtime_error &) { // unsupported or malformed tables
    }
    return 0;
}
