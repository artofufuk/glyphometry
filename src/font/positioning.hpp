#pragma once

#include "lookup_engine.hpp"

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
    Positioning(GlyphRun &run, const LayoutTable &gpos, std::vector<Position> &positions);

    void apply_lookup(std::size_t index);

  private:
    std::vector<Position> &positions_;

    bool apply_subtable(const LayoutTable::Lookup &lookup, std::size_t subtable, std::size_t i, int depth) override;

    void adjust(std::size_t i, const Value &value);
    bool single(std::size_t subtable, std::size_t i);
    bool pair(const LayoutTable::Lookup &lookup, std::size_t subtable, std::size_t i);
    bool cursive(const LayoutTable::Lookup &lookup, std::size_t subtable, std::size_t i);
    bool mark(const LayoutTable::Lookup &lookup, std::size_t subtable, std::size_t i);

    std::optional<std::size_t> glyph_under_mark(std::size_t mark) const;
    std::optional<std::size_t> mark_under_mark(const LayoutTable::Lookup &lookup, std::size_t mark) const;
    std::optional<Anchor> base_anchor(std::size_t base_array, std::size_t index, std::size_t classes,
                                      std::size_t mark_class) const;
    std::optional<Anchor> ligature_anchor(std::size_t ligature_array, std::size_t index, std::size_t classes,
                                          std::size_t mark_class, const Item &mark, const Item &ligature) const;
};

// Adds to each attached glyph the offset of what it is attached to.
void place_attachments(std::vector<Position> &positions);

} // namespace glyphometry::layout
