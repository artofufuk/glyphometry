#pragma once

#include <glyphometry/layout.hpp>

#include "layout_data.hpp"
#include "unicode_data.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace glyphometry::layout {

// GDEF glyph classes.
constexpr unsigned base_glyph = 1, ligature_glyph = 2, mark_glyph = 3;

// Lookup flags.
constexpr std::uint16_t right_to_left = 0x0001, ignore_bases = 0x0002, ignore_ligatures = 0x0004,
                        ignore_marks = 0x0008, mark_attachment_type = 0xFF00;

// Values of the planned features, a few bits for each. See ShapePlan.
using Mask = std::uint64_t;

// A character on its way to a glyph, or a glyph while lookups change it.
struct Item {
    char32_t character{}; // zero when the text was given as glyphs
    GlyphId glyph{};
    std::size_t cluster{};
    Mask mask{};

    unicode::Category category{};
    std::uint8_t combining_class{}; // reordered classes, see normalization.cpp
    bool ignorable{};    // default ignorable and not substituted yet
    bool hidden{};       // ignorable, but lookups of GSUB match it all the same
    bool joiner{}, non_joiner{}; // ZWJ, ZWNJ
    bool continuation{}; // continues the grapheme of the character before it
    bool missing_space{}; // drawn with the space glyph, see fallback.cpp

    unsigned glyph_class{};
    unsigned attach_class{};
    unsigned ligature{};  // nonzero for ligatures and the marks that followed their components
    unsigned component{}; // the component a mark followed, from 1; 0 when none
    unsigned components{1};
    bool substituted{}, ligated{}, multiplied{};

    // Set by the shapers of scripts whose syllables are reordered.
    std::uint8_t syllable{}, kind{}, position{};

    bool mark() const {
        return category == unicode::Category::nonspacing_mark || category == unicode::Category::spacing_mark ||
               category == unicode::Category::enclosing_mark;
    }
};

inline auto iterator_at(std::vector<Item> &items, std::size_t i) {
    return items.begin() + static_cast<std::ptrdiff_t>(i);
}

// Joins the clusters of the items from begin up to end, and those of the
// neighbours that share a cluster with them.
void merge_clusters(std::vector<Item> &items, std::size_t begin, std::size_t end);

// A lookup as a plan applies it. Nested lookups keep all but the lookup.
struct LookupUse {
    LookupUse(const LayoutTable &table, std::size_t index, Mask features = ~Mask{0});

    const LayoutTable::Lookup *lookup;
    std::uint16_t flag;
    bool positioning;
    Mask mask;
    // Whether ZWNJ and ZWJ are passed over while matching.
    bool skip_non_joiner = true, skip_joiner = true;
    bool per_syllable = false; // GSUB only
    bool random = false;       // the alternates of 'rand'
};

enum class Match { no, maybe, yes };

// The glyphs of a run while lookups change them, with the work and the growth
// that the run may still use.
class GlyphRun {
  public:
    GlyphRun(const Gdef &gdef, std::vector<Item> characters);

    std::vector<Item> items;

    std::size_t size() const { return items.size(); }
    // Throws when a font's lookups loop or do far more work than real fonts.
    void spend();
    // Reads the classes of an item from GDEF.
    void classify(Item &item) const;
    // Takes the classes of the glyph from GDEF, or `guess` if GDEF has none.
    void set_glyph(Item &item, GlyphId glyph, unsigned guess = 0) const;
    // Classes for a font whose GDEF does not have them.
    void guess_classes();
    // Replaces a glyph with any number of others.
    void replace(std::size_t i, const std::vector<GlyphId> &glyphs);
    void erase(std::size_t i);

    // Whether the lookup flags have a glyph skipped.
    bool skipped(const LookupUse &use, const Item &item) const;
    // The next or previous glyph that a lookup sees, if `test` accepts it.
    // `input` tells glyphs a lookup changes from the context around them.
    template <class Test>
    std::optional<std::size_t> next(const LookupUse &use, std::size_t i, bool input, std::uint8_t syllable,
                                    const Test &test) const {
        while (++i < items.size())
            if (const auto found = seen(use, items[i], input, syllable, test); found != Match::maybe)
                return found == Match::yes ? std::optional(i) : std::nullopt;
        return std::nullopt;
    }
    template <class Test>
    std::optional<std::size_t> previous(const LookupUse &use, std::size_t i, bool input, std::uint8_t syllable,
                                        const Test &test) const {
        while (i-- > 0)
            if (const auto found = seen(use, items[i], input, syllable, test); found != Match::maybe)
                return found == Match::yes ? std::optional(i) : std::nullopt;
        return std::nullopt;
    }

  private:
    const Gdef &gdef_;
    std::size_t max_items_, work_left_;

    // Whether a glyph is passed over: always, or only if it does not match.
    Match passed_over(const LookupUse &use, const Item &item, bool input) const;

    // yes: a match; no: the search ends; maybe: it goes on behind the glyph.
    template <class Test>
    Match seen(const LookupUse &use, const Item &item, bool input, std::uint8_t syllable, const Test &test) const {
        const auto skip = passed_over(use, item, input);
        if (skip == Match::yes)
            return Match::maybe;
        const bool allowed = (!input || (item.mask & use.mask)) && (!syllable || item.syllable == syllable);
        const auto match = allowed ? test(item) : Match::no;
        if (match == Match::yes || (match == Match::maybe && skip == Match::no))
            return Match::yes;
        return skip == Match::no ? Match::no : Match::maybe;
    }
};

} // namespace glyphometry::layout
