#pragma once

#include "lookup_engine.hpp"

#include <glyphometry/shaper.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace glyphometry::layout {

struct Position {
    enum class Attachment { none, mark, cursive };

    std::int32_t x_advance{}, y_advance{}, x_offset{}, y_offset{};
    Attachment attachment{};
    std::size_t parent{}; // the glyph this one is attached to
};

// GPOS: moves the glyphs of a run, which starts with their own advances.
class Positioning : public LookupEngine {
  public:
    // `deltas` is GDEF's variation store at a location, or null.
    Positioning(GlyphRun &run, const LayoutTable &gpos, Direction direction, const sfnt::StoreInstance *deltas,
                std::vector<Position> &positions);

    void apply_lookup(const LookupUse &use) { apply_to_all(use); }

  private:
    const Direction direction_;
    const sfnt::StoreInstance *deltas_;
    std::vector<Position> &positions_;

    bool apply_subtable(const LookupUse &use, std::size_t subtable, std::size_t i, int depth) override;

    void adjust(std::size_t i, const Value &value);
    bool single(std::size_t subtable, std::size_t i);
    bool pair(const LookupUse &use, std::size_t subtable, std::size_t i);
    bool cursive(const LookupUse &use, std::size_t subtable, std::size_t i);
    bool mark(const LookupUse &use, std::size_t subtable, std::size_t i);

    Value value(const PairValues &pair, bool second) const;
    void attach_cursively(std::size_t child, std::size_t parent, std::int32_t offset);
    void turn_chain(std::size_t i, std::size_t new_parent);
    std::int32_t &cross_offset(std::size_t i) const;

    std::optional<std::size_t> glyph_under_mark(const LookupUse &use, std::size_t bases, std::size_t mark) const;
    std::optional<std::size_t> mark_under_mark(const LookupUse &use, std::size_t mark) const;
    std::optional<Anchor> base_anchor(std::size_t base_array, std::size_t index, std::size_t classes,
                                      std::size_t mark_class) const;
    std::optional<Anchor> ligature_anchor(std::size_t ligature_array, std::size_t index, std::size_t classes,
                                          std::size_t mark_class, const Item &mark, const Item &ligature) const;
};

// Adds to each attached glyph the offset of what it is attached to.
void place_attachments(std::vector<Position> &positions, Direction direction);

constexpr bool horizontal(Direction d) { return d == Direction::left_to_right || d == Direction::right_to_left; }
constexpr bool backward(Direction d) { return d == Direction::right_to_left || d == Direction::bottom_to_top; }

} // namespace glyphometry::layout
