#pragma once

#include <glyphometry/metrics.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace glyphometry {

class FontFace;

struct Color {
    std::uint8_t red{}, green{}, blue{}, alpha{255};
    friend bool operator==(const Color &, const Color &) = default;
};

// CPAL: every palette has the same number of colors.
struct ColorPalette {
    std::vector<Color> colors;
    bool for_light_background{}, for_dark_background{};
    std::optional<unsigned> name; // an identifier of the name table
};

// A color as glyphs name it: an entry of the palette in use, faded by alpha.
struct PaletteColor {
    static constexpr unsigned text_color = 0xFFFF; // the color of the text and no entry
    unsigned entry{};
    double alpha{1};
    friend bool operator==(const PaletteColor &, const PaletteColor &) = default;
};

// One outline of COLR version 0, filled with one color.
struct ColorLayer {
    GlyphId glyph{};
    unsigned entry{};
    friend bool operator==(const ColorLayer &, const ColorLayer &) = default;
};

struct GradientStop {
    double offset{};
    PaletteColor color;
};
struct ColorLine {
    // How the colors go on before the first stop and after the last.
    enum class Extend { pad, repeat, reflect } extend{};
    std::vector<GradientStop> stops; // by offset
};

// The steps of a COLR version 1 picture in design units, at the location of
// the font. A paint fills or changes what the paints below it draw.
struct Paint {
    struct Layers {}; // from bottom to top
    struct Solid {
        PaletteColor color;
    };
    // The color line runs from the first point to the second. The third
    // point turns the direction in which the colors stay the same.
    struct LinearGradient {
        ColorLine line;
        std::array<double, 6> points;
    };
    struct RadialGradient {
        ColorLine line;
        std::array<double, 6> circles; // x, y and radius, twice
    };
    struct SweepGradient {
        ColorLine line;
        double x, y, start, end; // counterclockwise degrees from the x axis
    };
    struct Outline { // clips what is below to the outline of a glyph
        GlyphId glyph;
    };
    struct Glyph { // the picture of another glyph
        GlyphId glyph;
        std::optional<std::array<double, 4>> clip; // x and y minimum, x and y maximum
    };
    // x' = m[0]*x + m[2]*y + m[4], y' = m[1]*x + m[3]*y + m[5]
    struct Transform {
        std::array<double, 6> matrix;
    };
    // The values are those of the font: clear, source, backdrop, and so on.
    enum class Mode : std::uint8_t {
        clear, source, backdrop, source_over, backdrop_over, source_in, backdrop_in, source_out, backdrop_out,
        source_atop, backdrop_atop, exclusive_or, plus, screen, overlay, darken, lighten, color_dodge, color_burn,
        hard_light, soft_light, difference, exclusion, multiply, hue, saturation, color, luminosity
    };
    struct Composite { // two paints below: the source and the backdrop
        Mode mode;
    };

    std::variant<Layers, Solid, LinearGradient, RadialGradient, SweepGradient, Outline, Glyph, Transform, Composite>
        step;
    std::vector<Paint> below;
};

// A picture of one glyph at one size, from CBDT or sbix. The view belongs to
// the face. Distances are in pixels of the picture.
struct GlyphPicture {
    std::string format; // "png ", "jpg ", "tiff" or another tag of sbix
    std::span<const std::uint8_t> data;
    unsigned pixels_per_em{};
    unsigned width{}, height{}; // zero if the font does not say
    int left{}, bottom{};       // from the origin to the lower left corner
};

// What a font says about the color of its glyphs: palettes and layers (CPAL,
// COLR 0 and 1), pictures (CBDT, sbix) and SVG documents. The storage of the
// face must outlive a face made with borrow(). Damaged tables throw
// std::runtime_error.
class ColorFont {
  public:
    explicit ColorFont(const FontFace &face, const AxisLocation &location = {});

    [[nodiscard]] const std::vector<ColorPalette> &palettes() const noexcept;
    // Names of the palette entries as identifiers of the name table.
    [[nodiscard]] const std::vector<std::optional<unsigned>> &entry_names() const noexcept;
    // The color of a palette, or the given one of the text.
    [[nodiscard]] Color resolve(const PaletteColor &color, std::size_t palette = 0, Color text = {}) const;

    // Whether any table draws this glyph in its own way.
    [[nodiscard]] bool describes(GlyphId glyph) const;
    // The layers of version 0 from bottom to top, empty without any.
    [[nodiscard]] std::vector<ColorLayer> layers(GlyphId glyph) const;
    // The picture of version 1, or the layers of version 0 in the same form.
    [[nodiscard]] std::optional<Paint> paint(GlyphId glyph) const;

    // Sizes that the font has pictures for, in pixels per em, ascending.
    [[nodiscard]] const std::vector<unsigned> &picture_sizes() const noexcept;
    // The picture of the smallest size from the given one up that has the
    // glyph, else of the largest.
    [[nodiscard]] std::optional<GlyphPicture> picture(GlyphId glyph, unsigned pixels_per_em = 0xFFFF) const;

    // The SVG document of a glyph, decompressed. It may draw several glyphs;
    // the one asked for is its element "glyph" with the number of the glyph.
    [[nodiscard]] std::optional<std::string> svg(GlyphId glyph) const;

  private:
    struct Impl;
    std::shared_ptr<const Impl> impl_;
};

} // namespace glyphometry
