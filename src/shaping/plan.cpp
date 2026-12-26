#include "plan.hpp"

#include "positioning.hpp"
#include "script_shaper.hpp"
#include "scripts.hpp"
#include "substitution.hpp"

#include <algorithm>
#include <bit>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace glyphometry::layout {
namespace {

// One bit is set on every glyph, for features that are simply on. The others
// have bits of their own for their value.
constexpr Mask everywhere_bit = 1;
constexpr unsigned max_value_bits = 8, mask_bits = 64;
constexpr unsigned max_value = (1u << max_value_bits) - 1;

constexpr Mask bits_of(unsigned value, unsigned shift) { return Mask{value} << shift; }

} // namespace

ShapePlan::ShapePlan(const Shaper &shaper, const ShapeOptions &options, Tag script, Direction direction, bool has_text)
    : shaper_(shaper), options_(options), script_(script), direction_(direction),
      tables_{shaper.gsub_ ? &*shaper.gsub_ : nullptr, shaper.gpos_ ? &*shaper.gpos_ : nullptr} {
    choose_language(0);
    choose_language(1);
    script_shaper_ = has_text ? &layout::script_shaper(script, direction, chosen_scripts_[0]) : &default_shaper();
    mark_rules_ = script_shaper_;
    if (shaper.uses_morx(direction)) {
        tables_[0] = nullptr;
        // Apple's tables do all that a script needs.
        if (script_shaper_ != &default_shaper())
            script_shaper_ = &plain_shaper();
    }
    if (const auto needed = script_shaper_->positioning_script; !needed.empty() && chosen_scripts_[1] != needed)
        tables_[1] = nullptr;
    list_features();
    pause();
    merge_repeated();
    assign_masks();
    collect_lookups(0);
    collect_lookups(1);
}

void ShapePlan::choose_language(int table) {
    if (!tables_[table])
        return;
    const auto &all = tables_[table]->languages();
    for (const auto &script : opentype_scripts(script_)) {
        const auto find = [&](const std::string &language) {
            const auto found = std::find_if(all.begin(), all.end(), [&](const auto &l) {
                return l.script == script && l.language == language;
            });
            return found == all.end() ? nullptr : &*found;
        };
        if (std::none_of(all.begin(), all.end(), [&](const auto &l) { return l.script == script; }))
            continue;
        chosen_scripts_[table] = script;
        languages_[table] = find(options_.language);
        if (!languages_[table])
            languages_[table] = find("dflt");
        return;
    }
}

std::optional<std::size_t> ShapePlan::find_feature(int table, std::string_view tag) const {
    if (!languages_[table] || !tables_[table])
        return std::nullopt;
    for (const auto index : languages_[table]->features)
        if (tables_[table]->features()[index].tag == tag)
            return index;
    return std::nullopt;
}

bool ShapePlan::would_substitute(std::string_view tag, std::span<const GlyphId> glyphs, bool without_context) const {
    const auto feature = find_feature(0, tag);
    if (!feature || !mask(tag))
        return false;
    const auto &lookups = tables_[0]->feature_lookups(*feature, shaper_.font_.location);
    return std::any_of(lookups.begin(), lookups.end(), [&](std::size_t lookup) {
        return Substitution::takes(Gdef{shaper_.gdef_}, *tables_[0], lookup, glyphs, without_context);
    });
}

void ShapePlan::add(std::string_view tag, unsigned flags, unsigned value) {
    if (!options_.default_features &&
        std::none_of(options_.features.begin(), options_.features.end(), [&](const auto &f) { return f.tag == tag; }))
        return;
    features_.push_back({std::string(tag), flags, value, steps_.size()});
}

void ShapePlan::pause(Step then) { steps_.push_back(std::move(then)); }

void ShapePlan::list_features() {
    enable("rvrn");
    pause();
    if (direction_ == Direction::left_to_right) {
        enable("ltra");
        enable("ltrm");
    } else if (direction_ == Direction::right_to_left) {
        enable("rtla");
        add("rtlm"); // for characters without a mirrored one
    }
    for (const auto *tag : {"frac", "numr", "dnom"})
        add(tag);
    add("rand", everywhere | random_alternates, max_value);
    script_shaper_->list_features(*this);

    for (const auto *tag : {"abvm", "blwm", "ccmp", "locl"})
        enable(tag);
    for (const auto *tag : {"mark", "mkmk"})
        enable(tag, sees_joiners);
    enable("rlig");
    if (horizontal(direction_)) {
        for (const auto *tag : {"calt", "clig", "curs", "dist"})
            enable(tag);
        enable("kern", built_in);
        for (const auto *tag : {"liga", "rclt"})
            enable(tag);
    } else {
        enable("vert", any_script);
    }

    for (const auto &setting : options_.features) {
        const bool whole = setting.start == 0 && setting.end == FeatureSetting::to_end;
        // A lone feature that belongs to certain letters stays with them.
        const bool listed = std::any_of(features_.begin(), features_.end(),
                                        [&](const auto &f) { return f.tag == setting.tag && !(f.flags & everywhere); });
        if (!options_.default_features && listed && whole && setting.value == 1)
            continue;
        add(setting.tag, whole ? everywhere : 0u, std::min(setting.value, max_value));
    }
    script_shaper_->override_features(*this);
}

// A feature listed again takes the new value where the new one applies, but
// keeps its first place and its other flags.
void ShapePlan::merge_repeated() {
    std::vector<Feature> merged;
    for (auto &f : features_) {
        const auto same = std::find_if(merged.begin(), merged.end(), [&](const auto &m) { return m.tag == f.tag; });
        // The value every glyph starts with; the bits below must hold others.
        f.mask = f.flags & everywhere ? f.value : 0;
        if (same == merged.end()) {
            merged.push_back(f);
            continue;
        }
        if (f.flags & everywhere) {
            same->flags |= everywhere;
            same->value = f.value;
            same->mask = f.value;
        } else {
            same->flags &= ~static_cast<unsigned>(everywhere);
            same->value = std::max(same->value, f.value);
        }
        same->flags |= f.flags & built_in;
        same->stage = std::min(same->stage, f.stage);
    }
    features_ = std::move(merged);
}

void ShapePlan::assign_masks() {
    initial_mask_ = everywhere_bit;
    unsigned next = 1;
    std::vector<Feature> used;
    for (auto &f : features_) {
        const auto first_value = static_cast<unsigned>(f.mask);
        f.mask = 0;
        const bool found = find_feature(0, f.tag) || find_feature(1, f.tag) || f.flags & (built_in | any_script);
        if (!f.value || !found)
            continue;
        if (f.flags & everywhere && f.value == 1) {
            f.mask = everywhere_bit;
        } else {
            const auto bits = static_cast<unsigned>(std::bit_width(f.value));
            if (next + bits > mask_bits)
                throw std::length_error("too many features at once");
            f.shift = next;
            f.mask = bits_of((1u << bits) - 1, next);
            initial_mask_ |= bits_of(first_value, next);
            next += bits;
        }
        used.push_back(std::move(f));
    }
    features_ = std::move(used);
}

Mask ShapePlan::mask(std::string_view tag) const {
    const auto found = std::find_if(features_.begin(), features_.end(), [&](const auto &f) { return f.tag == tag; });
    return found == features_.end() ? 0 : bits_of(1, found->shift);
}

void ShapePlan::apply_settings(std::vector<Item> &items) const {
    for (const auto &setting : options_.features) {
        if (setting.start == 0 && setting.end == FeatureSetting::to_end)
            continue;
        const auto found = std::find_if(features_.begin(), features_.end(),
                                        [&](const auto &f) { return f.tag == setting.tag; });
        if (found == features_.end())
            continue;
        const auto value = bits_of(std::min(setting.value, max_value), found->shift) & found->mask;
        for (auto &item : items)
            if (item.cluster >= setting.start && item.cluster < setting.end)
                item.mask = (item.mask & ~found->mask) | value;
    }
}

void ShapePlan::collect_lookups(int table) {
    auto &stages = stages_[table];
    // GPOS has no pauses.
    stages.resize(table == 0 ? steps_.size() : 1);
    if (table == 0)
        for (std::size_t i = 0; i < steps_.size(); ++i)
            stages[i].then = steps_[i];
    if (!tables_[table])
        return;
    const auto &layout = *tables_[table];
    const auto add_lookups = [&](std::size_t stage, std::size_t feature, Mask mask, unsigned flags) {
        for (const auto index : layout.feature_lookups(feature, shaper_.font_.location)) {
            LookupUse use(layout, index, mask);
            use.skip_non_joiner = !(flags & sees_non_joiner);
            use.skip_joiner = !(flags & sees_joiner);
            use.per_syllable = table == 0 && flags & within_syllable;
            use.random = flags & random_alternates;
            auto &lookups = stages[stage].lookups;
            const auto at = std::lower_bound(lookups.begin(), lookups.end(), use.lookup,
                                             [](const LookupUse &a, const auto *lookup) { return a.lookup < lookup; });
            if (at == lookups.end() || at->lookup != use.lookup) {
                lookups.insert(at, use);
                continue;
            }
            at->mask |= mask;
            at->skip_non_joiner &= use.skip_non_joiner;
            at->skip_joiner &= use.skip_joiner;
            at->per_syllable &= use.per_syllable;
            at->random &= use.random;
        }
    };

    std::optional<std::size_t> required;
    if (languages_[table] && languages_[table]->required_feature)
        required = *languages_[table]->required_feature;
    std::size_t required_stage = 0;
    for (const auto &f : features_) {
        const auto stage = table == 0 ? f.stage : 0;
        if (required && layout.features()[*required].tag == f.tag)
            required_stage = stage;
        auto feature = find_feature(table, f.tag);
        if (!feature && f.flags & any_script) {
            const auto &all = layout.features();
            const auto found = std::find_if(all.begin(), all.end(), [&](const auto &a) { return a.tag == f.tag; });
            if (found != all.end())
                feature = static_cast<std::size_t>(found - all.begin());
        }
        if (feature)
            add_lookups(stage, *feature, f.mask, f.flags);
    }
    if (required)
        add_lookups(required_stage, *required, everywhere_bit, 0);
}

} // namespace glyphometry::layout
