#pragma once

#include "components.hpp"
#include "layout.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace glyphometry {

class FontFace;

// A glyph after shaping: its id, the index of the first character it came
// from, and its advance and offset in design units at the default location.
struct ShapedGlyph {
    GlyphId glyph{};
    std::size_t cluster{};
    std::int32_t x_advance{};
    std::int32_t y_advance{};
    std::int32_t x_offset{};
    std::int32_t y_offset{};
    friend bool operator==(const ShapedGlyph &, const ShapedGlyph &) = default;
};

struct ShapeOptions {
    // OpenType script and language system tags. An unknown script falls back
    // to "DFLT", then "dflt", then "latn"; an unknown language to the
    // script's default language system.
    std::string script = "DFLT";
    std::string language = "dflt";
    // Features applied to the whole run. The default is the set a shaper
    // applies to horizontal text without script-specific processing.
    std::vector<std::string> features = {"rvrn", "ccmp", "locl", "mark", "mkmk", "rlig", "calt", "clig",
                                         "curs", "dist", "kern", "liga", "rclt", "abvm", "blwm"};
    // Which alternate GSUB type 3 lookups choose, counted from zero.
    std::uint16_t alternate = 0;
};

// OpenType text layout for one run of left-to-right horizontal text.
//
// GSUB lookup types 1 to 6 and 8 and GPOS types 1 to 8 are applied with the
// lookup flags (ignored base glyphs, ligatures and marks, mark attachment
// classes and mark filtering sets) and GDEF glyph classes, in lookup list
// order: every GSUB lookup of the selected features, then every GPOS lookup.
// Mark advances are set to zero after positioning, and attached marks and
// cursive chains are placed relative to the glyphs they attach to, as
// HarfBuzz does for the default shaper.
//
// Not done: Unicode normalization, bidirectional reordering, script-specific
// shaping (Arabic joining, Indic reordering), variation instances, Device
// and VariationIndex adjustments, and vertical layout.
//
// Tables are read at construction; malformed data throws std::runtime_error
// when it is reached. Shaping stops at a fixed amount of work per input
// glyph, so nested or looping lookups cannot run without limit.
class Shaper {
public:
    struct Tables {
        std::span<const std::uint8_t> gsub; // empty when the font has none
        std::span<const std::uint8_t> gpos;
        std::span<const std::uint8_t> gdef;
        std::function<std::optional<GlyphId>(std::uint32_t)> cmap;
        std::function<unsigned(GlyphId)> advance;
    };

    explicit Shaper(const FontFace &face);
    explicit Shaper(Tables tables);

    [[nodiscard]] std::vector<ShapedGlyph> shape(std::u32string_view text, const ShapeOptions &options = {}) const;
    // Glyph ids in text order; clusters are their indices.
    [[nodiscard]] std::vector<ShapedGlyph> shape_glyphs(std::span<const GlyphId> glyphs,
                                                       const ShapeOptions &options = {}) const;

    // Lookups applied for the options, as (is GPOS, lookup index), in order.
    [[nodiscard]] std::vector<std::pair<bool, std::size_t>> plan(const ShapeOptions &options) const;

private:
    std::vector<std::uint8_t> gdef_;
    std::optional<LayoutTable> gsub_;
    std::optional<LayoutTable> gpos_;
    std::function<std::optional<GlyphId>(std::uint32_t)> cmap_;
    std::function<unsigned(GlyphId)> advance_;
};

} // namespace glyphometry
