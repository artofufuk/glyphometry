#pragma once

#include <glyphometry/geometry.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace glyphometry {

class FontFace;
using GlyphId = std::uint16_t;

// A location in user coordinates by axis tag. Missing axes take their
// defaults. Empty for static fonts.
using AxisLocation = std::map<std::string, Rational>;

struct LineMetrics {
    Rational ascender, descender, line_gap;
};

struct StrokeMetrics {
    Rational position, thickness; // position: the top of an underline, the top of a strikeout
};

// Font-wide measures in design units, at a location of a variable font (MVAR).
struct FontMetrics {
    explicit FontMetrics(const FontFace &face, const AxisLocation &location = {});

    unsigned units_per_em{};
    LineMetrics hhea;
    // Without an OS/2 table or before the version that added them, empty.
    std::optional<LineMetrics> typographic;
    std::optional<Rational> win_ascent, win_descent;
    std::optional<Rational> x_height, cap_height;
    std::optional<StrokeMetrics> underline, strikeout;
    // The metrics that the font asks lines to be set with: typographic when
    // OS/2 sets USE_TYPO_METRICS, else hhea, or typographic if hhea is zero.
    LineMetrics line;
    Rational italic_angle;    // degrees counterclockwise from vertical
    bool fixed_pitch{};
    std::array<int, 4> box{}; // head: x and y minimum, x and y maximum
    std::optional<unsigned> weight_class, width_class;
};

struct GlyphBox {
    std::int32_t x_min{}, y_min{}, x_max{}, y_max{};
    friend bool operator==(const GlyphBox &, const GlyphBox &) = default;
};

// Advances, vertical origins and boxes of glyphs at one location, rounded to
// design units. Uses HVAR, VVAR and VORG when the font has them, and phantom
// points or the font's line metrics when it does not. The face's storage must
// outlive a face made with borrow(). Not for concurrent use of one object.
class GlyphMetrics {
  public:
    explicit GlyphMetrics(const FontFace &face, const AxisLocation &location = {});

    [[nodiscard]] std::int32_t advance(GlyphId glyph) const;
    // Positive. Text set downwards moves the pen by its negative.
    [[nodiscard]] std::int32_t vertical_advance(GlyphId glyph) const;
    // Height of the vertical origin over the horizontal one. The origin lies
    // half an advance to the right.
    [[nodiscard]] std::int32_t vertical_origin(GlyphId glyph) const;
    // Box of the control points; empty for a glyph without outlines.
    [[nodiscard]] std::optional<GlyphBox> box(GlyphId glyph) const;
    // The location in normalized, post-avar coordinates.
    [[nodiscard]] const std::vector<Rational> &normalized() const noexcept;

  private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

} // namespace glyphometry
