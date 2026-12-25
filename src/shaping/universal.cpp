#include "script_shaper.hpp"

#include "arabic.hpp"
#include "syllables.hpp"
#include "text.hpp"

#include <algorithm>
#include <array>
#include <optional>

// The other scripts with clusters of letters and marks, after Microsoft's
// "Universal Shaping Engine": Tibetan, Sinhala, Javanese, Balinese, Tai Tham,
// N'Ko, Mongolian and many more. All of them share one grammar, and what a
// character does follows from its Unicode properties.

namespace glyphometry::layout {
namespace {

using unicode::Category;
using unicode::Positional;
using unicode::Syllabic;
using unicode::tag;

enum Kind : std::uint8_t {
    other, base, number, generic_base, ignorable, subjoined, halant, number_joiner, non_joiner, word_joiner, repha,
    stacked_consonant, halant_or_modifier, sakot, stacker, reordering_killer,
    glyph_sign, glyph_joiner, glyph_begin, glyph_end, glyph_mirror, glyph_mark, // of hieroglyphs
    final_above, final_below, final_after,
    medial_above, medial_below, medial_after, medial_before,
    modifier_above, modifier_below,
    vowel_above, vowel_below, vowel_after, vowel_before,
    vowel_mark_above, vowel_mark_below, vowel_mark_after, vowel_mark_before,
    symbol_mark_above, symbol_mark_below,
    end_mark_above, end_mark_below, end_mark_after,
    no_kind
};

enum Cluster : unsigned {
    virama_terminated, sakot_terminated, standard, number_joiner_terminated, numeral, symbol, hieroglyph, no_cluster,
    broken, lone
};

const SyllableGrammar &grammar() {
    static const SyllableGrammar grammar(
        {{"O", other}, {"B", base}, {"N", number}, {"GB", generic_base}, {"SUB", subjoined}, {"H", halant},
         {"HN", number_joiner}, {"ZWNJ", non_joiner}, {"WJ", word_joiner}, {"R", repha}, {"CS", stacked_consonant},
         {"HVM", halant_or_modifier}, {"Sk", sakot}, {"Stacker", stacker}, {"RK", reordering_killer}, {"G", glyph_sign},
         {"J", glyph_joiner}, {"SB", glyph_begin}, {"SE", glyph_end}, {"HR", glyph_mirror}, {"HM", glyph_mark},
         {"FAbv", final_above}, {"FBlw", final_below}, {"FPst", final_after}, {"MAbv", medial_above},
         {"MBlw", medial_below}, {"MPst", medial_after}, {"MPre", medial_before}, {"CMAbv", modifier_above},
         {"CMBlw", modifier_below}, {"VAbv", vowel_above}, {"VBlw", vowel_below}, {"VPst", vowel_after},
         {"VPre", vowel_before}, {"VMAbv", vowel_mark_above}, {"VMBlw", vowel_mark_below}, {"VMPst", vowel_mark_after},
         {"VMPre", vowel_mark_before}, {"SMAbv", symbol_mark_above}, {"SMBlw", symbol_mark_below},
         {"FMAbv", end_mark_above}, {"FMBlw", end_mark_below}, {"FMPst", end_mark_after}},
        {{"IS", "Stacker | RK"},
         {"h", "H | HVM | IS | Sk"},
         {"modifiers", "CMAbv* CMBlw* ((h B | SUB) CMAbv* CMBlw*)*"},
         {"medials", "MPre? MAbv? MBlw? MPst?"},
         {"vowels", "VPre* VAbv* VBlw* VPst* | H"},
         {"vowel_marks", "HVM? VMPre* VMAbv* VMBlw* VMPst*"},
         {"finals", "FAbv* FBlw* FPst*"},
         {"end_marks", "FMAbv* FMBlw* | FMPst?"},
         {"start", "(R | CS)? (B | GB)"},
         {"middle", "modifiers medials vowels vowel_marks (Sk B)*"},
         {"full_tail", "middle finals end_marks"},
         {"number_tail", "HN N (HN N)*"},
         {"open_number_tail", "(HN N)* HN"},
         {"symbol_tail", "SMAbv SMAbv* SMBlw* | SMBlw SMBlw*"},
         {"tail", "full_tail | middle Sk | symbol_tail | modifiers IS"},
         {"picture", "G HR? HM? SE*"}},
        {"start modifiers IS ZWNJ?", "start middle Sk ZWNJ?", "start full_tail ZWNJ?", "N open_number_tail ZWNJ?",
         "N number_tail? ZWNJ?", "O tail? ZWNJ?", "SB* picture (J SB* picture?)* ZWNJ?", "FMPst",
         "R? (tail | open_number_tail | number_tail) ZWNJ?", "any"});
    return grammar;
}

// The kind for each side that a mark can stand on.
struct Sides {
    Kind above, below, after, before;
};

Kind side_of(Positional positional, const Sides &sides) {
    switch (positional) {
    case Positional::top:
    case Positional::top_and_bottom:
    case Positional::top_and_bottom_and_right:
    case Positional::top_and_right:
        return sides.above;
    case Positional::bottom:
    case Positional::overstruck:
    case Positional::bottom_and_right:
    case Positional::bottom_and_left:
        return sides.below;
    case Positional::right:
        return sides.after;
    case Positional::left:
    case Positional::top_and_left:
    case Positional::top_and_left_and_right:
    case Positional::left_and_right:
    case Positional::top_and_bottom_and_left:
        return sides.before;
    default:
        return no_kind;
    }
}

// Characters whose kind does not follow from their Unicode properties, most of
// them marks that have no syllabic category.
struct Exception {
    char32_t first, last;
    Kind kind;
};
constexpr Exception exceptions[] = {
    {0x07EB, 0x07F3, vowel_mark_above}, {0x07FD, 0x07FD, vowel_mark_above}, {0x0859, 0x085B, modifier_below},
    {0x0DCA, 0x0DCA, halant_or_modifier},
    {0x0F18, 0x0F19, vowel_below}, {0x0F3E, 0x0F3E, vowel_after}, {0x0F3F, 0x0F3F, vowel_before},
    {0x0F71, 0x0F71, modifier_below}, {0x0F72, 0x0F72, vowel_below},
    {0x0F74, 0x0F74, vowel_above}, {0x0F7A, 0x0F7D, vowel_below}, {0x0F7F, 0x0F7F, other},
    {0x0F80, 0x0F80, vowel_below},
    {0x0F86, 0x0F87, vowel_mark_above},
    {0x1885, 0x1886, modifier_above}, {0x18A9, 0x18A9, modifier_below}, {0x193A, 0x193A, vowel_mark_above},
    {0x1A18, 0x1A18, vowel_above},
    {0x1A60, 0x1A60, sakot}, {0x1A7B, 0x1A7C, vowel_mark_above}, {0x1A7F, 0x1A7F, vowel_mark_below},
    {0x1B6B, 0x1B6B, symbol_mark_below}, {0x1B6C, 0x1B6C, symbol_mark_above}, {0x1B6D, 0x1B73, symbol_mark_below},
    {0x1BF2, 0x1BF3, reordering_killer}, {0x1CE2, 0x1CE8, vowel_mark_below}, {0x1CED, 0x1CED, vowel_mark_below},
    {0x1CF8, 0x1CF9, vowel_mark_above}, {0x2015, 0x2015, generic_base}, {0x2022, 0x2022, generic_base},
    {0x25FB, 0x25FE, generic_base}, {0x2D7F, 0x2D7F, halant}, {0xA9BE, 0xA9BE, medial_after},
    {0xAA29, 0xAA29, vowel_mark_above}, {0xAA35, 0xAA35, medial_above}, {0xAAB0, 0xAAB0, vowel_below},
    {0xAAB2, 0xAAB3, vowel_below}, {0xAAB4, 0xAAB4, vowel_above}, {0xAAB7, 0xAAB8, vowel_below},
    {0xAABE, 0xAABE, vowel_below},
    {0x10A0C, 0x10A0C, vowel_after}, {0x10A0D, 0x10A0D, vowel_mark_below}, {0x10A38, 0x10A38, modifier_below},
    {0x10AE5, 0x10AE6, modifier_below},
    {0x10D24, 0x10D26, vowel_mark_above}, {0x10D27, 0x10D27, modifier_above}, {0x10D69, 0x10D6D, vowel_above},
    {0x10EAB, 0x10EAC, vowel_above}, {0x10F46, 0x10F50, vowel_mark_below}, {0x10F82, 0x10F85, modifier_below},
    {0x11127, 0x11129, vowel_below}, {0x1112A, 0x1112B, vowel_above}, {0x1112D, 0x1112D, vowel_below},
    {0x11130, 0x11130, vowel_below}, {0x11131, 0x11132, vowel_above}, {0x11134, 0x11134, modifier_above},
    {0x11302, 0x11303, vowel_mark_above}, {0x113CE, 0x113CE, halant_or_modifier}, {0x113CF, 0x113CF, modifier_above},
    {0x114C1, 0x114C1, vowel_mark_above}, {0x11942, 0x11942, medial_after}, {0x11A3B, 0x11A3E, subjoined},
    {0x13000, 0x1342F, glyph_sign}, {0x13430, 0x13436, glyph_joiner}, {0x13437, 0x13437, glyph_begin},
    {0x13438, 0x13438, glyph_end}, {0x13439, 0x1343B, glyph_joiner}, {0x1343C, 0x1343C, glyph_begin},
    {0x1343D, 0x1343D, glyph_end}, {0x1343E, 0x1343E, glyph_begin}, {0x1343F, 0x1343F, glyph_end},
    {0x13440, 0x13440, glyph_mirror}, {0x13441, 0x13446, glyph_sign}, {0x13447, 0x13455, glyph_mark},
    {0x13460, 0x143FA, glyph_sign}, {0x16B30, 0x16B36, vowel_mark_above}, {0x16F4F, 0x16F4F, modifier_below},
    {0x16F51, 0x16F87, vowel_below}, {0x16F8F, 0x16F92, vowel_mark_below}, {0x1BC9D, 0x1BC9E, modifier_below},
    {0x1E130, 0x1E136, vowel_mark_above}, {0x1E2AE, 0x1E2AE, vowel_mark_above}, {0x1E2EC, 0x1E2EF, vowel_mark_above},
    {0x1E4EC, 0x1E4EF, vowel_above},
    {0x1E5EE, 0x1E5EF, vowel_below}, {0x1E944, 0x1E94A, modifier_above}};

Kind kind_of(char32_t c) {
    const auto exception = std::lower_bound(std::begin(exceptions), std::end(exceptions), c,
                                            [](const Exception &e, char32_t x) { return e.last < x; });
    if (exception != std::end(exceptions) && c >= exception->first)
        return exception->kind;
    const auto p = unicode::properties(c);

    const bool letter = p.category == Category::other_letter;
    const bool joins = p.joining == unicode::Joining::dual || p.joining == unicode::Joining::left ||
                       p.joining == unicode::Joining::right;
    switch (p.syllabic) {
    case Syllabic::joiner:
        return ignorable;
    case Syllabic::non_joiner:
        return non_joiner;
    default:
        break;
    }
    if (p.default_ignorable && p.mark())
        return ignorable;
    if (joins)
        return base;
    switch (p.syllabic) {
    case Syllabic::number:
    case Syllabic::consonant:
    case Syllabic::consonant_head_letter:
    case Syllabic::tone_letter:
    case Syllabic::vowel_independent:
        return base;
    case Syllabic::brahmi_joining_number:
        return number;
    case Syllabic::consonant_placeholder:
        return generic_base;
    case Syllabic::consonant_succeeding_repha:
        return side_of(p.positional, {final_above, final_below, final_after, no_kind});
    case Syllabic::consonant_final:
        return letter ? base : side_of(p.positional, {final_above, final_below, final_after, no_kind});
    case Syllabic::syllable_modifier:
        if (p.positional == Positional::none)
            return end_mark_after;
        return side_of(p.positional, {end_mark_above, end_mark_below, end_mark_after, no_kind});
    case Syllabic::consonant_medial:
    case Syllabic::consonant_initial_postfixed:
        if (letter && p.syllabic == Syllabic::consonant_medial)
            return base;
        return side_of(p.positional, {medial_above, medial_below, medial_after, medial_before});
    case Syllabic::nukta:
    case Syllabic::gemination_mark:
    case Syllabic::consonant_killer:
        return side_of(p.positional, {modifier_above, modifier_below, no_kind, no_kind});
    case Syllabic::consonant_subjoined:
        return letter ? base : subjoined;
    case Syllabic::consonant_with_stacker:
        return stacked_consonant;
    case Syllabic::virama:
        return halant;
    case Syllabic::number_joiner:
        return number_joiner;
    case Syllabic::invisible_stacker:
        return stacker;
    case Syllabic::reordering_killer:
        return reordering_killer;
    case Syllabic::consonant_preceding_repha:
    case Syllabic::consonant_prefixed:
        return repha;
    case Syllabic::pure_killer:
        return side_of(p.positional, {vowel_above, vowel_below, vowel_after, vowel_before});
    case Syllabic::vowel:
    case Syllabic::vowel_dependent:
        return letter ? base : side_of(p.positional, {vowel_above, vowel_below, vowel_after, vowel_before});
    case Syllabic::avagraha:
        return letter ? base : other;
    case Syllabic::bindu:
        if (letter)
            return base;
        [[fallthrough]];
    case Syllabic::tone_mark:
    case Syllabic::cantillation_mark:
    case Syllabic::register_shifter:
    case Syllabic::visarga:
        return side_of(p.positional, {vowel_mark_above, vowel_mark_below, vowel_mark_after, vowel_mark_before});
    default:
        break;
    }
    return p.default_ignorable ? word_joiner : other;
}

constexpr bool is_halant(const Item &i) {
    return !i.ligated && (i.kind == halant || i.kind == halant_or_modifier || i.kind == stacker);
}
constexpr bool behind_base(const Item &i) {
    return i.kind >= final_above && i.kind <= end_mark_after && i.kind != modifier_above && i.kind != modifier_below &&
           i.kind != symbol_mark_above && i.kind != symbol_mark_below;
}

template <class F> void for_clusters(std::vector<Item> &items, const F &f) {
    for (std::size_t start = 0, end; start < items.size(); start = end) {
        end = syllable_end(items, start);
        f(start, end);
    }
}

constexpr std::array<std::string_view, 4> form_tags = {"isol", "init", "medi", "fina"};

// The forms of whole clusters in scripts whose letters do not join by
// themselves.
void set_cluster_forms(ShapingContext &context) {
    enum Form { isolated, initial, medial, final };
    std::array<Mask, form_tags.size()> masks{};
    Mask all = 0;
    for (std::size_t i = 0; i < masks.size(); ++i)
        all |= masks[i] = context.plan.mask(form_tags[i]);
    if (!all)
        return;
    auto &items = context.run.items;
    std::optional<Form> before;
    std::size_t before_start = 0;
    const auto set = [&](std::size_t start, std::size_t end, Form form) {
        for (auto i = start; i < end; ++i)
            items[i].mask = (items[i].mask & ~all) | masks[form];
    };
    for_clusters(items, [&](std::size_t start, std::size_t end) {
        const auto type = syllable_type(items[start]);
        if (type == hieroglyph || type == no_cluster || type == lone) {
            before.reset();
            return;
        }
        if (before)
            set(before_start, start, before == final ? medial : initial);
        before = before ? final : isolated;
        set(start, end, *before);
        before_start = start;
    });
}

void find_clusters(ShapingContext &context) {
    // Ignorable characters do not count, nor does ZWNJ before a mark. They
    // belong to the cluster before them.
    auto &items = context.run.items;
    std::vector<Item> seen;
    std::vector<std::size_t> places;
    for (std::size_t i = 0; i < items.size(); ++i) {
        items[i].syllable = 0;
        if (items[i].kind == ignorable)
            continue;
        if (items[i].kind == non_joiner) {
            auto next = i + 1;
            while (next < items.size() && items[next].kind == ignorable)
                ++next;
            if (next < items.size() && items[next].mark())
                continue;
        }
        seen.push_back(items[i]);
        places.push_back(i);
    }
    grammar().split(seen);
    for (std::size_t k = 0; k < places.size(); ++k)
        for (auto i = places[k]; i < (k + 1 < places.size() ? places[k + 1] : items.size()); ++i)
            items[i].syllable = seen[k].syllable;

    if (const auto reph = context.plan.mask("rphf"))
        for_clusters(items, [&](std::size_t start, std::size_t end) {
            const std::size_t count = items[start].kind == repha ? 1 : 3;
            for (auto i = start; i < std::min(end, start + count); ++i)
                items[i].mask |= reph;
        });
}

void forget_substitutions(ShapingContext &context) {
    for (auto &item : context.run.items)
        item.substituted = false;
}

// What rphf and pref changed takes the place of a reph or a sign in front.
void mark_repha(ShapingContext &context) {
    const auto reph = context.plan.mask("rphf");
    auto &items = context.run.items;
    if (reph)
        for_clusters(items, [&](std::size_t start, std::size_t end) {
            for (auto i = start; i < end && items[i].mask & reph; ++i)
                if (items[i].substituted) {
                    items[i].kind = repha;
                    return;
                }
        });
}

void mark_before_forms(ShapingContext &context) {
    auto &items = context.run.items;
    for_clusters(items, [&](std::size_t start, std::size_t end) {
        for (auto i = start; i < end; ++i)
            if (items[i].substituted) {
                items[i].kind = vowel_before;
                return;
            }
    });
}

void reorder_cluster(std::vector<Item> &items, std::size_t start, std::size_t end) {
    // The reph goes to the end, but in front of all that follows the base.
    if (items[start].kind == repha && end - start > 1) {
        auto target = start;
        while (target + 1 < end && !behind_base(items[target + 1]) && !is_halant(items[target + 1]))
            ++target;
        merge_clusters(items, start, target + 1);
        move_item(items, start, target);
    }
    // Signs drawn before the base go to the start or behind the last halant.
    auto target = start;
    for (auto i = start; i < end; ++i) {
        const auto &item = items[i];
        if (is_halant(item)) {
            target = i + 1;
        } else if ((item.kind == vowel_before || item.kind == vowel_mark_before) && !item.component && target < i) {
            merge_clusters(items, target, i + 1);
            move_item(items, i, target);
        }
    }
}

void reorder(ShapingContext &context) {
    insert_dotted_circles(context, broken, base, 0, repha);
    auto &items = context.run.items;
    for_clusters(items, [&](std::size_t start, std::size_t end) {
        const auto type = syllable_type(items[start]);
        if (type == virama_terminated || type == sakot_terminated || type == standard || type == symbol ||
            type == broken)
            reorder_cluster(items, start, end);
    });
    for (auto &item : items)
        item.syllable = 0;
}

// Scripts whose letters join like Arabic ones.
bool letters_join(Tag script) {
    constexpr Tag scripts[] = {tag("Adlm"), tag("Chrs"), tag("Mand"), tag("Mani"), tag("Mong"), tag("Nkoo"),
                               tag("Ougr"), tag("Phag"), tag("Phlp"), tag("Rohg"), tag("Sogd")};
    return std::find(std::begin(scripts), std::end(scripts), script) != std::end(scripts);
}

class UniversalShaper : public ScriptShaper {
  public:
    UniversalShaper() {
        zero_marks = ZeroMarks::before_positioning;
        places_marks = false;
        normalization = Normalization::split_first;
    }

  private:
    void list_features(ShapePlan &plan) const override {
        const bool join = letters_join(plan.script());
        plan.pause([join](ShapingContext &c) {
            find_clusters(c);
            if (!join)
                set_cluster_forms(c);
        });
        plan.enable("locl", within_syllable);
        plan.enable("ccmp", within_syllable);
        plan.enable("nukt", within_syllable);
        plan.enable("akhn", sees_joiner | within_syllable);
        plan.pause(forget_substitutions);
        plan.add("rphf", sees_joiner | within_syllable);
        plan.pause(mark_repha);
        plan.pause(forget_substitutions);
        plan.enable("pref", sees_joiner | within_syllable);
        plan.pause(mark_before_forms);
        for (const auto *feature : {"rkrf", "abvf", "blwf", "half", "pstf", "vatu", "cjct"})
            plan.enable(feature, sees_joiner | within_syllable);
        plan.pause(reorder);
        for (const auto form : form_tags)
            plan.add(form);
        plan.pause();
        for (const auto *feature : {"abvs", "blws", "haln", "pres", "psts"})
            plan.enable(feature, sees_joiner);
    }

    void prepare_text(ShapingContext &context) const override { separate_lookalike_vowels(context); }

    std::optional<char32_t> compose(const ShapingContext &, char32_t a, char32_t b) const override {
        return unicode::properties(a).mark() ? std::nullopt : unicode::compose(a, b);
    }

    void set_masks(ShapingContext &context) const override {
        if (letters_join(context.plan.script()))
            set_form_masks(context.plan, context.run.items);
        for (auto &item : context.run.items)
            item.kind = kind_of(item.character);
    }
};

} // namespace

const ScriptShaper &universal_shaper() {
    static const UniversalShaper shaper;
    return shaper;
}

bool uses_universal_shaper(Tag script) {
    constexpr Tag scripts[] = {
        tag("Adlm"), tag("Ahom"), tag("Bali"), tag("Batk"), tag("Berf"), tag("Bhks"), tag("Brah"), tag("Bugi"),
        tag("Buhd"), tag("Cakm"), tag("Cham"), tag("Chrs"), tag("Cpmn"), tag("Diak"), tag("Dogr"), tag("Dupl"),
        tag("Egyp"), tag("Elym"), tag("Gara"), tag("Gong"), tag("Gonm"), tag("Gran"), tag("Gukh"), tag("Hano"),
        tag("Hmng"), tag("Hmnp"), tag("Java"), tag("Kali"), tag("Kawi"), tag("Khar"), tag("Khoj"), tag("Kits"),
        tag("Krai"), tag("Kthi"), tag("Lana"), tag("Lepc"), tag("Limb"), tag("Mahj"), tag("Maka"), tag("Mand"),
        tag("Mani"), tag("Marc"), tag("Medf"), tag("Modi"), tag("Mong"), tag("Mtei"), tag("Mult"), tag("Nagm"),
        tag("Nand"), tag("Newa"), tag("Nkoo"), tag("Onao"), tag("Ougr"), tag("Phag"), tag("Phlp"), tag("Plrd"),
        tag("Rjng"), tag("Rohg"), tag("Saur"), tag("Shrd"), tag("Sidd"), tag("Sidt"), tag("Sind"), tag("Sinh"),
        tag("Sogd"), tag("Sogo"), tag("Soyo"), tag("Sund"), tag("Sunu"), tag("Sylo"), tag("Tagb"), tag("Takr"),
        tag("Tale"), tag("Tavt"), tag("Tayo"), tag("Tfng"), tag("Tglg"), tag("Tibt"), tag("Tirh"), tag("Tnsa"),
        tag("Todr"), tag("Tols"), tag("Toto"), tag("Tutg"), tag("Vith"), tag("Wcho"), tag("Yezi"), tag("Zanb")};
    return std::binary_search(std::begin(scripts), std::end(scripts), script);
}

} // namespace glyphometry::layout
