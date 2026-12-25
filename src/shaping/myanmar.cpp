#include "script_shaper.hpp"

#include "syllables.hpp"
#include "text.hpp"

#include <algorithm>

// Myanmar, after "Developing OpenType Fonts for Myanmar Script". Medial ra and
// the vowel sign e move in front of the base, and nga with an asat and a
// virama at the start goes over it.

namespace glyphometry::layout {
namespace {

using unicode::Positional;
using unicode::Syllabic;

enum Kind : std::uint8_t {
    other, consonant, vowel, ra, virama, non_joiner, joiner, placeholder, dotted_circle, stacked_consonant, asat,
    medial_ya, medial_ra, medial_wa, medial_ha, medial_la, sign_above, sign_below, sign_before, sign_after,
    anusvara, dot_below, visarga, tone, variation_selector
};

enum Position : std::uint8_t {
    sign_in_front, in_front, base_position, behind_base, below_base_marks, below_base, behind_below_base
};

enum Syllable : unsigned { consonant_syllable, lone_joiner, broken_cluster, no_syllable };

const SyllableGrammar &grammar() {
    static const SyllableGrammar grammar(
        {{"C", consonant}, {"V", vowel}, {"Ra", ra}, {"H", virama}, {"ZWNJ", non_joiner}, {"ZWJ", joiner},
         {"Placeholder", placeholder}, {"Circle", dotted_circle}, {"CS", stacked_consonant}, {"As", asat},
         {"MY", medial_ya}, {"MR", medial_ra}, {"MW", medial_wa}, {"MH", medial_ha}, {"ML", medial_la},
         {"Above", sign_above}, {"Below", sign_below}, {"Before", sign_before}, {"After", sign_after},
         {"A", anusvara}, {"DB", dot_below}, {"SM", visarga}, {"PT", tone}, {"VS", variation_selector}},
        {{"z", "ZWJ | ZWNJ"},
         {"kinzi", "Ra As H"},
         {"letter", "C | Ra | V"},
         {"medials", "MY? As? MR? ((MW MH? ML? | MH ML? | ML) As?)?"},
         {"signs", "(Before VS?)* Above* Below* A* (DB As?)?"},
         {"after", "After MH? ML? As* Above* A* (DB As?)?"},
         {"tones", "SM | PT A* DB? As?"},
         {"complex", "As* medials signs after* tones* z?"},
         {"tail", "(H letter VS?)* (H | complex)"}},
        {"(kinzi | CS)? (letter | Placeholder | Circle) VS? tail", "z", "kinzi? VS? tail", "any"});
    return grammar;
}

constexpr bool among(char32_t c, char32_t first, char32_t last) { return c >= first && c <= last; }

Kind kind_of(char32_t c) {
    switch (c) {
    case 0x1004: case 0x101B: case 0x105A:
        return ra;
    case 0x1032: case 0x1036:
        return anusvara;
    case 0x1037:
        return dot_below;
    case 0x1039:
        return virama;
    case 0x103A:
        return asat;
    case 0x103B: case 0x105E: case 0x105F:
        return medial_ya;
    case 0x103C:
        return medial_ra;
    case 0x103D: case 0x1082:
        return medial_wa;
    case 0x103E:
        return medial_ha;
    case 0x1060:
        return medial_la;
    case 0x1038: case 0x108F: case 0x109A: case 0x109B: case 0x109C: case 0xAA7C: case 0xAA7D:
        return visarga;
    case 0x1063: case 0x1064: case 0xAA7B:
        return tone;
    case 0x104E:
        return consonant;
    case 0x25CC:
        return dotted_circle;
    case 0x104A: case 0x104B: case 0x2015: case 0x2022:
        return placeholder;
    default:
        break;
    }
    if (among(c, 0x1087, 0x108D))
        return visarga;
    if (among(c, 0x1069, 0x106D))
        return tone;
    if (among(c, 0xFE00, 0xFE0F))
        return variation_selector;
    if (among(c, 0x25FB, 0x25FE))
        return placeholder;
    const auto p = unicode::properties(c);
    switch (p.syllabic) {
    case Syllabic::consonant:
    case Syllabic::consonant_dead:
        return consonant;
    case Syllabic::consonant_placeholder:
    case Syllabic::number:
        return placeholder;
    case Syllabic::consonant_with_stacker:
        return stacked_consonant;
    case Syllabic::vowel:
    case Syllabic::vowel_independent:
        return vowel;
    case Syllabic::joiner:
        return joiner;
    case Syllabic::non_joiner:
        return non_joiner;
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

bool can_be_base(const Item &item) {
    return !item.ligated && (item.kind == consonant || item.kind == stacked_consonant || item.kind == ra ||
                             item.kind == vowel || item.kind == placeholder || item.kind == dotted_circle);
}

void place(std::vector<Item> &items, std::size_t start, std::size_t end) {
    const bool kinzi = start + 3 <= end && items[start].kind == ra && items[start + 1].kind == asat &&
                       items[start + 2].kind == virama;
    auto i = start;
    for (; kinzi && i < start + 3; ++i)
        items[i].position = behind_base;
    auto base = i;
    while (base < end && !can_be_base(items[base]))
        ++base;
    if (base == end)
        base = kinzi ? start : i;
    for (; i < base; ++i)
        items[i].position = in_front;
    if (i < end)
        items[i++].position = base_position;

    std::uint8_t position = behind_base;
    for (; i < end; ++i) {
        auto &item = items[i];
        if (item.kind == medial_ra) {
            item.position = in_front;
        } else if (item.kind == sign_before) {
            item.position = sign_in_front;
        } else if (item.kind == variation_selector) {
            item.position = items[i - 1].position;
        } else if (position == behind_base && item.kind == sign_below) {
            item.position = position = below_base;
        } else if (position == below_base && item.kind == anusvara) {
            item.position = below_base_marks;
        } else if (position == below_base && item.kind != sign_below) {
            item.position = position = behind_below_base;
        } else {
            item.position = position;
        }
    }
}

void reorder_syllable(std::vector<Item> &items, std::size_t start, std::size_t end) {
    place(items, start, end);
    for (auto i = start + 1; i < end; ++i) {
        auto to = i;
        while (to > start && items[to - 1].position > items[i].position)
            --to;
        if (to == i)
            continue;
        merge_clusters(items, to, i + 1);
        move_item(items, i, to);
    }
    // Of several signs in front the last is the outermost.
    const auto signs_end = std::find_if(iterator_at(items, start), iterator_at(items, end),
                                        [](const Item &i) { return i.position != sign_in_front; });
    const auto count = static_cast<std::size_t>(signs_end - iterator_at(items, start));
    if (count < 2)
        return;
    std::reverse(iterator_at(items, start), signs_end);
    auto first = start;
    for (auto i = start; i < start + count; ++i)
        if (items[i].kind == sign_before) { // selectors follow their sign
            std::reverse(iterator_at(items, first), iterator_at(items, i + 1));
            first = i + 1;
        }
}

void reorder(ShapingContext &context) {
    insert_dotted_circles(context, broken_cluster, dotted_circle, 0);
    auto &items = context.run.items;
    for (std::size_t start = 0, end; start < items.size(); start = end) {
        end = syllable_end(items, start);
        if (const auto type = syllable_type(items[start]); type == consonant_syllable || type == broken_cluster)
            reorder_syllable(items, start, end);
    }
}

void forget_syllables(ShapingContext &context) {
    for (auto &item : context.run.items)
        item.syllable = 0;
}

class MyanmarShaper : public ScriptShaper {
  public:
    MyanmarShaper() {
        zero_marks = ZeroMarks::before_positioning;
        places_marks = false;
        normalization = Normalization::split_first;
    }

  private:
    void list_features(ShapePlan &plan) const override {
        plan.pause([](ShapingContext &c) { grammar().split(c.run.items); });
        plan.enable("locl", within_syllable);
        plan.enable("ccmp", within_syllable);
        plan.pause(reorder);
        for (const auto *feature : {"rphf", "pref", "blwf", "pstf"}) {
            plan.enable(feature, sees_joiner | within_syllable);
            plan.pause();
        }
        plan.pause(forget_syllables);
        for (const auto *feature : {"pres", "abvs", "blws", "psts"})
            plan.enable(feature, sees_joiner);
    }

    void set_masks(ShapingContext &context) const override {
        for (auto &item : context.run.items)
            item.kind = kind_of(item.character);
    }
};

} // namespace

const ScriptShaper &myanmar_shaper() {
    static const MyanmarShaper shaper;
    return shaper;
}

} // namespace glyphometry::layout
