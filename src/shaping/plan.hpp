#pragma once

#include "glyph_run.hpp"

#include <glyphometry/shaper.hpp>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace glyphometry::layout {

class ScriptShaper;
using unicode::Tag;

// What a feature asks of the lookups it brings in.
enum FeatureFlags : unsigned {
    everywhere = 1,           // on for every glyph unless a setting says otherwise
    sees_non_joiner = 2,      // lookups match ZWNJ as a glyph instead of passing over it
    sees_joiner = 4,          // likewise ZWJ
    sees_joiners = sees_non_joiner | sees_joiner,
    within_syllable = 8,
    random_alternates = 16,
    built_in = 32,            // has an effect even when the font lacks it
    any_script = 64,          // taken from another script if the run's own lacks it
};

struct ShapingContext;

// Lookups of a font that a run needs, in stages. Within a stage they run in
// lookup list order, whichever features they belong to. Between stages the
// shaper of the script may work on the run.
class ShapePlan {
  public:
    using Step = std::function<void(ShapingContext &)>;
    struct Stage {
        std::vector<LookupUse> lookups;
        Step then;
    };

    ShapePlan(const Shaper &shaper, const ShapeOptions &options, Tag script, Direction direction, bool has_text);

    const ScriptShaper &script_shaper() const { return *script_shaper_; }
    // How the script treats marks, also where Apple's tables do the rest.
    const ScriptShaper &mark_rules() const { return *mark_rules_; }
    Tag script() const { return script_; }
    Direction direction() const { return direction_; }

    const std::vector<Stage> &substitution() const { return stages_[0]; }
    const std::vector<Stage> &positioning() const { return stages_[1]; }

    // The bits that are set on every glyph.
    Mask initial_mask() const { return initial_mask_; }
    // The bits that turn a feature on, or none if nothing uses it.
    Mask mask(std::string_view tag) const;
    // Settings that hold for a part of the text.
    void apply_settings(std::vector<Item> &items) const;

    // Whether the font has a feature for the script in GSUB or in GPOS.
    bool has_substitution(std::string_view tag) const { return find_feature(0, tag).has_value(); }
    bool has_positioning(std::string_view tag) const { return find_feature(1, tag).has_value(); }
    // Whether GPOS serves the script at all.
    bool uses_positioning() const { return tables_[1] != nullptr; }
    // The script whose lookups apply, as the font names it. Empty if none.
    std::string_view chosen_substitution_script() const { return chosen_scripts_[0]; }
    // Whether a lookup of the feature takes the glyphs as its whole input.
    bool would_substitute(std::string_view tag, std::span<const GlyphId> glyphs, bool without_context) const;

    // For the shapers of scripts, which list their features in order.
    void add(std::string_view tag, unsigned flags = 0, unsigned value = 1);
    void enable(std::string_view tag, unsigned flags = 0) { add(tag, flags | everywhere); }
    void disable(std::string_view tag) { add(tag, everywhere, 0); }
    void pause(Step then = {});

  private:
    struct Feature {
        std::string tag;
        unsigned flags, value;
        std::size_t stage;
        unsigned shift = 0;
        Mask mask = 0;
    };

    const Shaper &shaper_;
    const ShapeOptions &options_;
    Tag script_;
    Direction direction_;
    const ScriptShaper *script_shaper_, *mark_rules_;
    const LayoutTable *tables_[2];
    const LayoutTable::Language *languages_[2]{};
    std::string chosen_scripts_[2];
    std::vector<Feature> features_;
    std::vector<Step> steps_;
    std::vector<Stage> stages_[2];
    Mask initial_mask_ = 0;

    void choose_language(int table);
    std::optional<std::size_t> find_feature(int table, std::string_view tag) const;
    void list_features();
    void merge_repeated();
    void assign_masks();
    void collect_lookups(int table);
};

// The text and the font as the steps of shaping see them.
struct ShapingContext {
    const ShapePlan &plan;
    const Shaper::Tables &font;
    GlyphRun &run;

    std::optional<GlyphId> glyph(char32_t c) const { return font.cmap ? font.cmap(c) : std::nullopt; }
};

} // namespace glyphometry::layout
