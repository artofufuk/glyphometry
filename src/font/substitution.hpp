#pragma once

#include "lookup_engine.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace glyphometry::layout {

// GSUB: replaces glyphs in the run.
class Substitution : public LookupEngine {
  public:
    // `alternate` picks the glyph of alternate substitutions, from zero.
    Substitution(GlyphRun &run, const LayoutTable &gsub, std::uint16_t alternate);

    void apply_lookup(std::size_t index);

  private:
    std::uint16_t alternate_;
    unsigned last_ligature_ = 0;

    bool apply_subtable(const LayoutTable::Lookup &lookup, std::size_t subtable, std::size_t i, int depth) override;

    void substitute(std::size_t i, GlyphId glyph);
    bool single(std::size_t subtable, std::size_t i);
    bool one_to_many(std::size_t subtable, std::size_t i, bool choose_one);
    bool ligature(const LayoutTable::Lookup &lookup, std::size_t subtable, std::size_t i);
    bool reverse_chained(const LayoutTable::Lookup &lookup, std::size_t subtable, std::size_t i);
    void join(const std::vector<std::size_t> &matched, GlyphId glyph);
};

} // namespace glyphometry::layout
