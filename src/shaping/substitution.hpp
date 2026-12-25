#pragma once

#include "lookup_engine.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace glyphometry::layout {

// GSUB: replaces glyphs in the run.
class Substitution : public LookupEngine {
  public:
    Substitution(GlyphRun &run, const LayoutTable &gsub) : LookupEngine(run, gsub) {}

    void apply_lookup(const LookupUse &use);
    // Whether a lookup has the glyphs as its whole input.
    static bool takes(const Gdef &gdef, const LayoutTable &gsub, std::size_t lookup, std::span<const GlyphId> glyphs,
                      bool without_context);

  private:
    unsigned last_ligature_ = 0;
    std::uint64_t random_ = 1;

    bool apply_subtable(const LookupUse &use, std::size_t subtable, std::size_t i, int depth) override;

    void substitute(std::size_t i, GlyphId glyph);
    bool single(std::size_t subtable, std::size_t i);
    bool one_to_many(const LookupUse &use, std::size_t subtable, std::size_t i, bool choose_one);
    std::size_t alternate(const LookupUse &use, const Item &item, std::size_t count);
    bool ligature(const LookupUse &use, std::size_t subtable, std::size_t i);
    bool reverse_chained(const LookupUse &use, std::size_t subtable, std::size_t i, int depth);
    void join(const std::vector<std::size_t> &matched, GlyphId glyph);
};

} // namespace glyphometry::layout
