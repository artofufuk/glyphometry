#pragma once

#include <glyphometry/typeface.hpp>

namespace glyphometry {
struct KerningPair {
    std::uint32_t left{}, right{}; // Unicode scalars
    int adjustment{}; // Add to the advance of the left glyph, in design units
};

struct DesignAnchor {
    std::uint32_t scalar{};
    std::string name;
    Point position;
};

struct FontDesign {
    TypefaceOptions options;
    std::vector<Letter> letters;
    std::vector<KerningPair> kerning;
    std::vector<DesignAnchor> anchors;
};

// Compile outlines and horizontal kerning into a static TrueType font.
// Named anchors remain editor metadata and are retained in UFO source.
[[nodiscard]] Typeface compile_design(const FontDesign &design, std::stop_token stop = {});

// Validate editable geometry and references without encoding any files.
// An empty design is valid for editing, but cannot be exported.
void validate_source(const FontDesign &design, std::stop_token stop = {});

// A deterministic UFO 3 ZIP, with unconverted source curves, independent
// of the TrueType grid. Coordinates must lie on the 1/64 design grid.
[[nodiscard]] std::vector<std::uint8_t> write_ufo(const FontDesign &design, std::stop_token stop = {});
} // namespace glyphometry
