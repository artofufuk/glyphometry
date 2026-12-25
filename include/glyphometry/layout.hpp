#pragma once

#include "components.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace glyphometry {

// OpenType layout tables (GSUB and GPOS), read as data and queried the way a
// shaper applies one lookup: subtables in order, the first one that matches
// wins. Text is not shaped; feature selection is left to the caller.
//
// The table is copied. Every count, offset and record is checked against its
// length when the table is read or queried, and a malformed table throws
// std::runtime_error. Extension lookups (GSUB type 7, GPOS type 9) are
// resolved, so lookups report the type of their subtables.
class LayoutTable {
public:
    enum class Kind { substitution, positioning };

    struct Language {
        std::string script;   // four characters, as stored
        std::string language; // "dflt" for the script's default language system
        std::optional<std::uint16_t> required_feature;
        std::vector<std::uint16_t> features; // indices into features()
    };

    struct Feature {
        std::string tag;
        std::vector<std::uint16_t> lookups; // indices into lookups()
    };

    struct Lookup {
        std::uint16_t type{};  // resolved: never 7 in GSUB or 9 in GPOS
        std::uint16_t flag{};
        bool extension{};
        std::vector<std::size_t> subtables; // byte offsets within the table
        // Index into GDEF's mark glyph sets when the flag's UseMarkFilteringSet bit is set.
        std::optional<std::uint16_t> mark_filtering_set{};
    };

    // The value record a pair adjustment applies to the first glyph.
    struct PairValue {
        std::int16_t x_placement{};
        std::int16_t y_placement{};
        std::int16_t x_advance{};
        std::int16_t y_advance{};
        friend bool operator==(const PairValue &, const PairValue &) = default;
    };

    struct Ligature {
        std::vector<GlyphId> components; // the first glyph included
        GlyphId glyph{};
        friend bool operator==(const Ligature &, const Ligature &) = default;
    };

    LayoutTable(std::span<const std::uint8_t> table, Kind kind);

    [[nodiscard]] Kind kind() const noexcept { return kind_; }
    [[nodiscard]] const std::vector<Language> &languages() const noexcept { return languages_; }
    [[nodiscard]] const std::vector<Feature> &features() const noexcept { return features_; }
    [[nodiscard]] const std::vector<Lookup> &lookups() const noexcept { return lookups_; }
    // The lookups of a feature at a location of a variable font, in normalized
    // coordinates, where FeatureVariations may replace those of features().
    [[nodiscard]] const std::vector<std::uint16_t> &feature_lookups(std::size_t feature,
                                                                    std::span<const Rational> normalized) const;
    // The table as read; Lookup::subtables are offsets into these bytes.
    [[nodiscard]] std::span<const std::uint8_t> bytes() const noexcept { return bytes_; }

    // GSUB type 1: the substitute for `glyph`, or nullopt when no subtable covers it.
    [[nodiscard]] std::optional<GlyphId> single_substitute(std::size_t lookup, GlyphId glyph) const;
    // GSUB type 1: every (input, substitute) pair, first subtable winning, by input glyph.
    [[nodiscard]] std::vector<std::pair<GlyphId, GlyphId>> single_substitutions(std::size_t lookup) const;

    // GSUB type 4: the ligature formed at the start of `glyphs`, or nullopt.
    [[nodiscard]] std::optional<Ligature> ligature(std::size_t lookup, std::span<const GlyphId> glyphs) const;
    // GSUB type 4: every ligature in subtable and table order; an entry with
    // the same components as an earlier one is left out, as it never applies.
    [[nodiscard]] std::vector<Ligature> ligatures(std::size_t lookup) const;

    // GPOS type 2: the adjustment of `first` before `second`, or nullopt when
    // no subtable applies to the pair.
    [[nodiscard]] std::optional<PairValue> pair_value(std::size_t lookup, GlyphId first, GlyphId second) const;

private:
    std::vector<std::uint8_t> bytes_;
    Kind kind_;
    std::vector<Language> languages_;
    std::vector<Feature> features_;
    std::vector<Lookup> lookups_;

    // Features that change where every condition holds.
    struct Condition {
        std::uint16_t axis;
        std::int16_t minimum, maximum; // F2Dot14
    };
    struct Variation {
        std::optional<std::vector<Condition>> conditions; // empty: a condition of an unknown kind
        std::vector<Feature> features;
        std::vector<std::uint16_t> replaced; // indices into features_, for each of features
    };
    std::vector<Variation> variations_;

    void read_variations(std::size_t at);
    const Lookup &lookup_of(std::size_t lookup, std::uint16_t type) const;
};

} // namespace glyphometry
