#include "script_shaper.hpp"

#include "syllables.hpp"
#include "text.hpp"

#include <algorithm>

// Khmer, after "Developing OpenType Fonts for Khmer Script". A coeng turns the
// letter behind it into a subscript. Subscript ro and the vowel signs that are
// drawn to the left move in front of the base.

namespace glyphometry::layout {
namespace {

using unicode::Positional;
using unicode::Syllabic;

enum Kind : std::uint8_t {
    other, consonant, vowel, ro, coeng, non_joiner, joiner, placeholder, dotted_circle,
    sign_above, sign_below, sign_before, sign_after,
    robat,       // register shifters and robat, right behind their letter
    upper_mark,  // among the vowel signs
    closing_mark // at the end of the syllable
};

enum Syllable : unsigned { consonant_syllable, broken_cluster, no_syllable };

const SyllableGrammar &grammar() {
    static const SyllableGrammar grammar(
        {{"C", consonant}, {"V", vowel}, {"Ro", ro}, {"H", coeng}, {"ZWNJ", non_joiner}, {"ZWJ", joiner},
         {"Placeholder", placeholder}, {"Circle", dotted_circle}, {"Above", sign_above}, {"Below", sign_below},
         {"Before", sign_before}, {"After", sign_after}, {"Robat", robat}, {"Upper", upper_mark},
         {"Closing", closing_mark}},
        {{"z", "ZWJ | ZWNJ"},
         {"letter", "C | Ro | V"},
         {"cn", "letter (z? Robat)?"},
         {"upper", "(z* Upper)*"},
         {"signs", "Before? upper Below? upper (z? Above)? upper After?"},
         {"tail", "upper signs upper (H letter)? Closing*"},
         {"cluster", "Robat? (H cn)* (H | tail)"}},
        {"(cn | Placeholder | Circle) cluster", "cluster", "any"});
    return grammar;
}

Kind kind_of(char32_t c) {
    const auto p = unicode::properties(c);
    switch (c) {
    case 0x179A:
        return ro;
    case 0x17C9: case 0x17CA: case 0x17CC:
        return robat;
    case 0x17C6: case 0x17CB: case 0x17CD: case 0x17CE: case 0x17CF: case 0x17D0: case 0x17D1:
        return upper_mark;
    case 0x17C7: case 0x17C8: case 0x17D3: case 0x17DD:
        return closing_mark;
    case 0x17D9:
        return placeholder;
    case 0x25CC:
        return dotted_circle;
    default:
        break;
    }
    switch (p.syllabic) {
    case Syllabic::consonant:
        return consonant;
    case Syllabic::vowel_independent:
        return vowel;
    case Syllabic::invisible_stacker:
    case Syllabic::virama:
        return coeng;
    case Syllabic::joiner:
        return joiner;
    case Syllabic::non_joiner:
        return non_joiner;
    case Syllabic::number:
    case Syllabic::consonant_placeholder:
        return placeholder;
    case Syllabic::vowel_dependent:
        break;
    default:
        return other;
    }
    switch (p.positional) {
    case Positional::left:
        return sign_before;
    case Positional::top:
        return sign_above;
    case Positional::bottom:
        return sign_below;
    default:
        return sign_after;
    }
}

void reorder_syllable(ShapingContext &context, std::size_t start, std::size_t end) {
    auto &items = context.run.items;
    const auto &plan = context.plan;
    const auto behind = plan.mask("blwf") | plan.mask("abvf") | plan.mask("pstf");
    const auto before = plan.mask("pref"), after_ro = plan.mask("cfar");
    for (auto i = start + 1; i < end; ++i)
        items[i].mask |= behind;

    // At most two subscripts, and ro ends the count.
    unsigned subscripts = 0;
    for (auto i = start + 1; i < end; ++i) {
        if (items[i].kind == coeng && subscripts <= 2 && i + 1 < end) {
            ++subscripts;
            if (items[i + 1].kind != ro)
                continue;
            items[i].mask |= before;
            items[i + 1].mask |= before;
            merge_clusters(items, start, i + 2);
            move_item(items, i, start);
            move_item(items, i + 1, start + 1);
            for (auto k = i + 2; k < end; ++k)
                items[k].mask |= after_ro;
            subscripts = 2;
        } else if (items[i].kind == sign_before) {
            merge_clusters(items, start, i + 1);
            move_item(items, i, start);
        }
    }
}

void reorder(ShapingContext &context) {
    insert_dotted_circles(context, broken_cluster, dotted_circle, 0);
    auto &items = context.run.items;
    for (std::size_t start = 0, end; start < items.size(); start = end) {
        end = syllable_end(items, start);
        if (syllable_type(items[start]) != no_syllable)
            reorder_syllable(context, start, end);
    }
}

void forget_syllables(ShapingContext &context) {
    for (auto &item : context.run.items)
        item.syllable = 0;
}

class KhmerShaper : public ScriptShaper {
  public:
    KhmerShaper() {
        zero_marks = ZeroMarks::never;
        places_marks = false;
        normalization = Normalization::split_first;
    }

  private:
    void list_features(ShapePlan &plan) const override {
        constexpr unsigned flags = sees_joiners | within_syllable;
        plan.pause([](ShapingContext &c) { grammar().split(c.run.items); });
        plan.pause(reorder);
        plan.enable("locl", within_syllable);
        plan.enable("ccmp", within_syllable);
        for (const auto *feature : {"pref", "blwf", "abvf", "pstf", "cfar"})
            plan.add(feature, flags);
        plan.pause(forget_syllables);
        for (const auto *feature : {"pres", "abvs", "blws", "psts"})
            plan.enable(feature, sees_joiners);
    }

    // clig has the ligatures that the script needs.
    void override_features(ShapePlan &plan) const override {
        plan.enable("clig");
        plan.disable("liga");
    }

    std::optional<std::pair<char32_t, char32_t>> decompose(const ShapingContext &, char32_t c) const override {
        // Vowel signs around the base: a part before it that is a sign of its
        // own, and the rest.
        constexpr char32_t sign_e = 0x17C1;
        if (c == 0x17BE || c == 0x17BF || c == 0x17C0 || c == 0x17C4 || c == 0x17C5)
            return std::pair{sign_e, c};
        return unicode::decompose(c);
    }

    std::optional<char32_t> compose(const ShapingContext &, char32_t a, char32_t b) const override {
        return unicode::properties(a).mark() ? std::nullopt : unicode::compose(a, b);
    }

    void set_masks(ShapingContext &context) const override {
        for (auto &item : context.run.items)
            item.kind = kind_of(item.character);
    }
};

} // namespace

const ScriptShaper &khmer_shaper() {
    static const KhmerShaper shaper;
    return shaper;
}

} // namespace glyphometry::layout
