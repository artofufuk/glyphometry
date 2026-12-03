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
    return 0;
}
