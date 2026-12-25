#pragma once

#include "variation_store.hpp"
#include <glyphometry/color.hpp>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace glyphometry::sfnt {

// CPAL.
struct Palettes {
    explicit Palettes(Bytes table);

    std::vector<ColorPalette> palettes;
    std::vector<std::optional<unsigned>> entry_names;
};

// COLR, versions 0 and 1.
class ColorLayers {
  public:
    // The axes are those of fvar, for the deltas of version 1.
    ColorLayers(Bytes table, unsigned glyph_count, unsigned axes = 0);

    [[nodiscard]] std::vector<bool> coverage() const;
    [[nodiscard]] std::vector<ColorLayer> layers(GlyphId glyph) const;
    [[nodiscard]] std::optional<Paint> paint(GlyphId glyph, const StoreInstance *deltas) const;
    [[nodiscard]] const std::optional<VariationStore> &store() const { return store_; }

  private:
    class Reader;
    std::optional<std::size_t> base_record(GlyphId glyph) const;
    std::optional<std::size_t> base_paint(GlyphId glyph) const;

    Bytes table_, base_, layer_;
    unsigned glyph_count_;
    // Version 1. The lists are empty when the font has none.
    std::size_t base_paints_ = 0, layer_paints_ = 0, clips_ = 0;
    std::size_t base_paint_count_ = 0, layer_paint_count_ = 0, clip_count_ = 0;
    std::optional<DeltaIndexMap> delta_map_;
    std::optional<VariationStore> store_;
};

// Pictures of glyphs in CBLC with CBDT, or in sbix.
class Pictures {
  public:
    Pictures(Bytes index, Bytes data, unsigned glyph_count);
    Pictures(Bytes sbix, unsigned glyph_count);

    [[nodiscard]] std::vector<bool> coverage() const;
    [[nodiscard]] const std::vector<unsigned> &sizes() const { return sizes_; }
    [[nodiscard]] std::optional<GlyphPicture> find(GlyphId glyph, unsigned pixels_per_em) const;
    // The tables with the pictures of the marked glyphs alone: sbix by itself,
    // or CBLC and CBDT.
    [[nodiscard]] std::vector<std::uint8_t> subset_sbix(const std::vector<bool> &glyphs) const;
    [[nodiscard]] std::pair<std::vector<std::uint8_t>, std::vector<std::uint8_t>>
    subset_bitmaps(const std::vector<bool> &glyphs) const;

  private:
    struct Entry {
        std::size_t offset, length;
        unsigned format;
        std::size_t metrics; // in the index, zero if they are with the picture
    };
    struct Subtable {
        unsigned first, last;
        Bytes bytes;
        std::size_t at; // in the index
    };
    struct Strike {
        unsigned pixels_per_em;
        Bytes glyphs;                    // sbix
        std::vector<Subtable> subtables; // CBLC
        std::size_t at;                  // of its record in CBLC
    };
    std::optional<Entry> entry(const Strike &strike, GlyphId glyph) const;
    std::optional<GlyphPicture> read(const Strike &strike, GlyphId glyph) const;
    std::optional<GlyphPicture> read_sbix(const Strike &strike, GlyphId glyph) const;

    Bytes index_, data_{};
    unsigned glyph_count_;
    bool sbix_;
    std::vector<Strike> strikes_; // by size
    std::vector<unsigned> sizes_;
};

// The index of the SVG table. Documents are only read on demand.
class SvgDocuments {
  public:
    SvgDocuments(Bytes table, unsigned glyph_count);

    [[nodiscard]] std::vector<bool> coverage() const;
    [[nodiscard]] std::optional<std::string> document(GlyphId glyph) const;
    // The table with the documents that draw any of the marked glyphs, or
    // nothing when none does.
    [[nodiscard]] std::vector<std::uint8_t> subset(const std::vector<bool> &glyphs) const;

  private:
    Bytes list_;
    unsigned count_, glyph_count_;
};

// The glyphs that a font draws with color tables and not with their outlines.
// Empty when it has no such table.
template <class Find> std::vector<bool> color_coverage(const Find &find, unsigned glyph_count) {
    std::vector<bool> covered;
    const auto add = [&](const std::vector<bool> &more) {
        covered.resize(glyph_count);
        for (std::size_t i = 0; i < more.size(); ++i)
            covered[i] = covered[i] || more[i];
    };
    if (const auto colr = find("COLR"))
        add(ColorLayers(*colr, glyph_count).coverage());
    const auto index = find("CBLC"), data = find("CBDT");
    if (index && data)
        add(Pictures(*index, *data, glyph_count).coverage());
    if (const auto sbix = find("sbix"))
        add(Pictures(*sbix, glyph_count).coverage());
    if (const auto svg = find("SVG "))
        add(SvgDocuments(*svg, glyph_count).coverage());
    return covered;
}

} // namespace glyphometry::sfnt
