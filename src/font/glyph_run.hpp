#pragma once

#include <glyphometry/layout.hpp>

#include "layout_data.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace glyphometry::layout {

// GDEF glyph classes.
constexpr unsigned base_glyph = 1, ligature_glyph = 2, mark_glyph = 3;

// Lookup flags.
constexpr std::uint16_t right_to_left = 0x0001, ignore_bases = 0x0002, ignore_ligatures = 0x0004,
                        ignore_marks = 0x0008, mark_attachment_type = 0xFF00;

struct Item {
    GlyphId glyph{};
    std::size_t cluster{};
    unsigned glyph_class{};
    unsigned attach_class{};
    unsigned ligature{};      // nonzero for ligatures and the marks that followed their components
    unsigned component{};     // the component a mark followed, from 1; 0 when none
    unsigned components{1};
};

// The glyphs of a run while lookups change them, with the work and the growth
// that the run may still use.
class GlyphRun {
  public:
    GlyphRun(const Gdef &gdef, std::span<const GlyphId> glyphs);

    std::vector<Item> items;

    std::size_t size() const { return items.size(); }
    // Throws when a font's lookups loop or do far more work than real fonts.
    void spend();
    void set_glyph(Item &item, GlyphId glyph) const;
    // Replaces a glyph with any number of others.
    void replace(std::size_t i, const std::vector<GlyphId> &glyphs);

    // Whether the lookup flags have a glyph skipped.
    bool skipped(const LayoutTable::Lookup &lookup, const Item &item) const;
    std::optional<std::size_t> next(const LayoutTable::Lookup &lookup, std::size_t i) const;
    std::optional<std::size_t> previous(const LayoutTable::Lookup &lookup, std::size_t i) const;

  private:
    const Gdef &gdef_;
    std::size_t max_items_, work_left_;
};

} // namespace glyphometry::layout
