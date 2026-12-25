#pragma once

#include "glyph_run.hpp"
#include <glyphometry/shaper.hpp>

#include <span>
#include <vector>

namespace glyphometry::layout {

// The glyph changes of Apple's layout: state machines in `morx` that
// rearrange, replace, join and insert glyphs. Fonts of macOS use them in
// place of GSUB.
class Morx {
  public:
    explicit Morx(std::span<const std::uint8_t> table);

    // Runs the subtables that are on by default or by a setting that is on
    // for the whole text. OpenType tags stand for the settings Apple has for
    // the same thing.
    void apply(GlyphRun &run, Direction direction, std::span<const FeatureSetting> features) const;

  private:
    sfnt::Bytes table_;
    unsigned chains_;
};

} // namespace glyphometry::layout
