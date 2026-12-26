#pragma once

#include "positioning.hpp"

#include <span>
#include <vector>

namespace glyphometry::layout {

// The positioning of Apple's layout: `kerx`, with the anchors of `ankr`. It
// moves pairs, single glyphs of a context, and marks onto their letters.
class Kerx {
  public:
    // The tables may be empty.
    Kerx(std::span<const std::uint8_t> kerx, std::span<const std::uint8_t> ankr);

    // Kerning changes glyphs whose mask has a bit of `feature`; anchors and
    // movement across the line do not depend on it.
    void apply(GlyphRun &run, Mask feature, Direction direction, std::vector<Position> &positions) const;

  private:
    sfnt::Bytes table_, anchors_;
};

} // namespace glyphometry::layout
