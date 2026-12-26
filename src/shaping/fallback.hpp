#pragma once

#include "plan.hpp"
#include "positioning.hpp"

#include <vector>

// What glyphs get from Unicode when the font has no lookups for it.

namespace glyphometry::layout {

// Advances of space characters that the font lacks.
void size_missing_spaces(const ShapingContext &context, Direction direction, std::vector<Position> &positions);

// The kern table. Pairs of glyphs move in the direction of the run.
class KernTable {
  public:
    // From the table bytes, which are empty when the font has none.
    explicit KernTable(std::span<const std::uint8_t> bytes);

    bool empty() const { return subtables_.empty(); }
    // A table that also moves glyphs across the line, or by state machines,
    // is one of Apple's that places marks by itself.
    bool places_across() const { return places_across_; }
    bool has_machine() const { return has_machine_; }
    // Changes glyphs whose mask has a bit of `feature`.
    void apply(GlyphRun &run, Mask feature, Direction direction, std::vector<Position> &positions) const;

  private:
    struct Subtable {
        Bytes data;
        std::size_t header;
        unsigned format;
        bool horizontal, cross_stream;
    };
    std::vector<Subtable> subtables_;
    bool places_across_ = false, has_machine_ = false;

    static std::int32_t pair(const Subtable &subtable, GlyphId first, GlyphId second);
};

// Moves combining classes to where marks are drawn, for place_marks.
void sort_by_place(std::vector<Item> &items);

// Stacks marks over, under and beside their base from glyph boxes.
void place_marks(const ShapingContext &context, Direction direction, std::vector<Position> &positions);

} // namespace glyphometry::layout
