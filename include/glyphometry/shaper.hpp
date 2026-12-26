#pragma once

#include "components.hpp"
#include "layout.hpp"
#include "metrics.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace glyphometry {

class FontFace;

namespace sfnt {
class VariationStore;
class StoreInstance;
} // namespace sfnt

namespace layout {
class ShapePlan;
struct ShapingContext;
} // namespace layout

enum class Direction { automatic, left_to_right, right_to_left, top_to_bottom, bottom_to_top };

// A glyph after shaping: its id, the index of the first character it came
// from, and its advance and offset in design units. The pen moves down the
// page by negative vertical advances.
struct ShapedGlyph {
    GlyphId glyph{};
    std::size_t cluster{};
    std::int32_t x_advance{};
    std::int32_t y_advance{};
    std::int32_t x_offset{};
    std::int32_t y_offset{};
    friend bool operator==(const ShapedGlyph &, const ShapedGlyph &) = default;
};

// Turns a feature on or off, or picks one of its alternates from 1, for the
// characters from start up to end.
struct FeatureSetting {
    static constexpr std::size_t to_end = std::numeric_limits<std::size_t>::max();

    std::string tag;
    unsigned value = 1;
    std::size_t start = 0, end = to_end;
};

struct ShapeOptions {
    // An ISO 15924 script ("Arab") or an OpenType script tag ("arab"). When
    // empty the first character that belongs to one script decides. Scripts
    // that the font lacks fall back to "DFLT", then "dflt", then "latn".
    std::string script{};
    // An OpenType language system tag such as "TRK ". An unknown language
    // falls back to the script's default language system.
    std::string language = "dflt";
    Direction direction = Direction::automatic; // from the script
    std::vector<FeatureSetting> features{};
    // Whether to apply the features that text has without asking, such as
    // ligatures, kerning, marks and the forms of Arabic letters. Without
    // them only `features` apply.
    bool default_features = true;
};

// OpenType text layout for one run: text of one script and one direction.
//
// Characters are normalized to what the font has, then the font's GSUB and
// GPOS lookups run with the features of the script. Arabic letters take
// their joining forms. Without GPOS the kern table applies and marks are
// placed over their base from glyph boxes. The glyphs come in visual order,
// from left to right or from top to bottom. The result follows HarfBuzz.
//
// Splitting a paragraph into runs of one script and direction is up to the
// caller. See docs/shaping.md for the scripts that need more than this.
//
// Tables are read at construction; malformed data throws std::runtime_error
// when it is reached. Shaping stops at a fixed amount of work per input
// glyph, so nested or looping lookups cannot run without limit.
class Shaper {
public:
    // Parts of a font. All but cmap and advance may be left out.
    struct Tables {
        std::span<const std::uint8_t> gsub;
        std::span<const std::uint8_t> gpos;
        std::span<const std::uint8_t> gdef;
        std::span<const std::uint8_t> kern;
        std::span<const std::uint8_t> morx; // changes glyphs in place of GSUB
        std::span<const std::uint8_t> kerx; // places glyphs in place of GPOS
        std::span<const std::uint8_t> ankr; // the anchors that kerx names
        std::function<std::optional<GlyphId>(std::uint32_t)> cmap;
        // The glyph of a character before a variation selector.
        std::function<std::optional<GlyphId>(std::uint32_t, std::uint32_t)> variant;
        std::function<std::int32_t(GlyphId)> advance;
        // As in GlyphMetrics: a positive advance, and the origin's height.
        std::function<std::int32_t(GlyphId)> vertical_advance;
        std::function<std::int32_t(GlyphId)> vertical_origin;
        std::function<std::optional<GlyphBox>(GlyphId)> box;
        unsigned units_per_em = 1000;
        std::vector<Rational> location; // normalized; empty for a static font
    };

    // The location is in user coordinates; missing axes take their defaults.
    explicit Shaper(const FontFace &face, const AxisLocation &location = {});
    explicit Shaper(Tables tables);

    [[nodiscard]] std::vector<ShapedGlyph> shape(std::u32string_view text, const ShapeOptions &options = {}) const;
    // Glyph ids in text order; clusters are their indices. Without characters
    // there is no normalization, and script-specific forms are left out.
    [[nodiscard]] std::vector<ShapedGlyph> shape_glyphs(std::span<const GlyphId> glyphs,
                                                       const ShapeOptions &options = {}) const;

    // Lookups applied for the options, as (is GPOS, lookup index), in order.
    [[nodiscard]] std::vector<std::pair<bool, std::size_t>> plan(const ShapeOptions &options) const;

private:
    std::vector<std::uint8_t> gdef_, kern_, morx_, kerx_, ankr_;
    std::optional<LayoutTable> gsub_, gpos_;
    std::shared_ptr<const sfnt::VariationStore> store_; // GDEF
    std::shared_ptr<const sfnt::StoreInstance> deltas_; // at the location
    Tables font_;

    [[nodiscard]] std::vector<ShapedGlyph> apply_plan(layout::ShapingContext &context, Direction direction,
                                                     const ShapeOptions &options) const;
    // Fonts of macOS with both tables are drawn with morx there, except down
    // the page.
    [[nodiscard]] bool uses_morx(Direction direction) const;
    friend class layout::ShapePlan;
};

} // namespace glyphometry
