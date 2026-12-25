#pragma once

#include "plan.hpp"

#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace glyphometry::layout {

// What the text of a script needs beyond the common features.
class ScriptShaper {
  public:
    virtual ~ScriptShaper() = default;

    // When marks lose their advances.
    enum class ZeroMarks { never, before_positioning, after_positioning };
    ZeroMarks zero_marks = ZeroMarks::after_positioning;
    // Whether to place marks by glyph boxes if the font does not place them.
    bool places_marks = true;
    // none: characters stay as they are. as_needed: a character splits if the
    // font lacks it. split_first: characters split and are then composed.
    enum class Normalization { none, as_needed, split_first };
    Normalization normalization = Normalization::as_needed;
    // Positioning of the font applies only if GPOS has this script.
    std::string_view positioning_script{};

    // Features before and after the ones every script has.
    virtual void list_features(ShapePlan &) const {}
    virtual void override_features(ShapePlan &) const {}
    // Works on the characters in text order.
    virtual void prepare_text(ShapingContext &) const {}
    virtual std::optional<std::pair<char32_t, char32_t>> decompose(const ShapingContext &, char32_t c) const {
        return unicode::decompose(c);
    }
    virtual std::optional<char32_t> compose(const ShapingContext &, char32_t a, char32_t b) const {
        return unicode::compose(a, b);
    }
    // Rearranges the marks of one base, which are sorted by combining class.
    virtual void order_marks(const ShapingContext &, std::vector<Item> &, std::size_t, std::size_t) const {}
    // Sets the masks of features that depend on the characters.
    virtual void set_masks(ShapingContext &) const {}
};

// The shaper of a script whose lookups come from the given GSUB script.
const ScriptShaper &script_shaper(Tag script, Direction direction, std::string_view chosen_script);

const ScriptShaper &default_shaper();
// Leaves characters and marks to the font.
const ScriptShaper &plain_shaper();
const ScriptShaper &arabic_shaper();
const ScriptShaper &hebrew_shaper();
const ScriptShaper &thai_shaper();
const ScriptShaper &hangul_shaper();
const ScriptShaper &indic_shaper();
const ScriptShaper &khmer_shaper();
const ScriptShaper &myanmar_shaper();
const ScriptShaper &universal_shaper();
bool uses_universal_shaper(Tag script);

} // namespace glyphometry::layout
