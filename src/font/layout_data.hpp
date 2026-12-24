#pragma once

#include <glyphometry/components.hpp>

#include "sfnt_reader.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

// The small tables that GSUB, GPOS and GDEF share. Positions are byte offsets
// into the whole table and every read is checked against its length.

namespace glyphometry::layout {

using sfnt::Bytes;

// Follows a 16-bit offset stored at `field` and counted from `base`. A zero
// offset is an error that names the missing part.
std::size_t follow(const Bytes &b, std::size_t base, std::size_t field, const char *what);

std::optional<std::size_t> coverage_index(const Bytes &b, std::size_t at, GlyphId glyph);

// Class 0 holds every glyph that the table does not list.
std::uint16_t class_of(const Bytes &b, std::size_t at, GlyphId glyph);

struct Value {
    std::int16_t x_placement{}, y_placement{}, x_advance{}, y_advance{};
};

// Device and VariationIndex offsets count in the size but are not applied.
std::size_t value_size(std::uint16_t format);
Value read_value(const Bytes &b, std::size_t at, std::uint16_t format);

// Finds the values of a pair in a PairPos subtable, those of the first glyph
// followed by those of the second.
struct PairValues {
    std::size_t first, second; // positions
    std::uint16_t first_format, second_format;
};
std::optional<PairValues> pair_values(const Bytes &b, std::size_t subtable, GlyphId first, GlyphId second);

struct Anchor {
    std::int32_t x{}, y{};
};
Anchor read_anchor(const Bytes &b, std::size_t at);

class Gdef {
  public:
    // From the table bytes, which are empty when the font has none.
    explicit Gdef(std::span<const std::uint8_t> bytes);

    unsigned glyph_class(GlyphId glyph) const;
    unsigned attach_class(GlyphId glyph) const;
    bool in_mark_set(std::uint16_t set, GlyphId glyph) const;

  private:
    Bytes b_;
    std::optional<std::size_t> glyph_classes_, attach_classes_, mark_sets_;
};

} // namespace glyphometry::layout
