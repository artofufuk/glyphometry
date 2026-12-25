#include "script_shaper.hpp"

#include "substitution.hpp"
#include "syllables.hpp"
#include "text.hpp"

#include <algorithm>
#include <array>
#include <optional>

// Devanagari, Bengali, Gurmukhi, Gujarati, Oriya, Tamil, Telugu, Kannada and
// Malayalam, after "Developing OpenType Fonts" for those scripts. A syllable
// has one base consonant. The others before it lose their vowel and become
// half forms, those behind it stand below or after the base. Vowel signs that
// are drawn to the left move there, and ra at the start turns into a mark
// over the syllable, the reph. Where the documents leave room the result
// follows Uniscribe, as HarfBuzz does.

namespace glyphometry::layout {
namespace {

using unicode::Positional;
using unicode::Syllabic;
using unicode::tag;

// What a character is in a syllable.
enum Kind : std::uint8_t {
    other, consonant, ra, vowel, nukta, virama, non_joiner, joiner, vowel_sign, vowel_sign_after_bindu, bindu, accent,
    placeholder, dotted_circle, register_shifter, repha, medial, symbol, stacked_consonant
};

// Where it goes, from left to right.
enum Position : std::uint8_t {
    at_start, becomes_reph, before_half_forms, half_form, base_position, after_base, above_base, before_below,
    below_base, after_below, before_after_forms, after_form, after_all_forms, syllable_mark, at_end
};

enum Syllable : unsigned {
    consonant_syllable, vowel_syllable, standalone_cluster, symbol_cluster, broken_cluster, no_syllable
};

const SyllableGrammar &grammar() {
    static const SyllableGrammar grammar(
        {{"C", consonant}, {"Ra", ra}, {"V", vowel}, {"N", nukta}, {"H", virama}, {"ZWNJ", non_joiner}, {"ZWJ", joiner},
         {"M", vowel_sign}, {"MB", vowel_sign_after_bindu}, {"SM", bindu}, {"A", accent}, {"Placeholder", placeholder},
         {"Circle", dotted_circle}, {"RS", register_shifter}, {"Repha", repha}, {"CM", medial}, {"Symbol", symbol},
         {"CS", stacked_consonant}},
        {{"n", "(ZWNJ? RS)? (N N?)?"},
         {"z", "ZWJ | ZWNJ"},
         {"reph", "Ra H | Repha"},
         {"cn", "(C | Ra) ZWJ? n?"},
         {"signs", "(z* (M | SM? MB) N? H?)*"},
         {"marks", "(z? SM SM? ZWNJ?)? A*"},
         {"halant", "z? H (ZWJ N?)?"},
         {"tail", "(halant cn)* CM? (halant | H ZWNJ | signs) marks"}},
        {"(Repha | CS)? cn tail", "reph? V n? (ZWJ | tail)",
         "((Repha | CS)? Placeholder | reph? Circle) n? tail", "Symbol N? marks", "reph? n? tail",
         "any"});
    return grammar;
}

struct Rules {
    Tag script;
    char32_t virama;
    Position reph; // after_base, before_below, after_below, before_after_forms or after_all_forms
    // How ra becomes a reph: with the virama alone, with a joiner behind it,
    // or as a character of its own in its place in speech.
    enum class RephFrom { virama, joiner, character } reph_from = RephFrom::virama;
    bool below_forms_before_base = true;
};
constexpr Rules all_rules[] = {
    {tag("Deva"), 0x094D, before_after_forms},
    {tag("Beng"), 0x09CD, after_below},
    {tag("Guru"), 0x0A4D, before_below},
    {tag("Gujr"), 0x0ACD, before_after_forms},
    {tag("Orya"), 0x0B4D, after_base},
    {tag("Taml"), 0x0BCD, after_all_forms},
    {tag("Telu"), 0x0C4D, after_all_forms, Rules::RephFrom::joiner, false},
    {tag("Knda"), 0x0CCD, after_all_forms, Rules::RephFrom::virama, false},
    {tag("Mlym"), 0x0D4D, after_base, Rules::RephFrom::character}};

const Rules &rules_for(Tag script) {
    return *std::find_if(std::begin(all_rules), std::end(all_rules) - 1,
                         [&](const auto &r) { return r.script == script; });
}

constexpr bool among(char32_t c, char32_t first, char32_t last) { return c >= first && c <= last; }

Kind kind_of(char32_t c, Syllabic syllabic) {
    switch (c) {
    case 0x0930: case 0x09B0: case 0x09F0: case 0x0A30: case 0x0AB0:
    case 0x0B30: case 0x0BB0: case 0x0C30: case 0x0CB0: case 0x0D30:
        return ra;
    case 0x0953: case 0x0954: case 0x11301: case 0x11302: case 0x11303:
        return bindu;
    case 0x0A40:
        return vowel_sign_after_bindu;
    case 0x0A51:
        return vowel_sign;
    case 0x0A72: case 0x0A73: case 0x1CF5: case 0x1CF6:
        return consonant;
    case 0x0AFB: case 0x0B55: case 0x1133B: case 0x1133C:
        return nukta;
    case 0x09FC: case 0x0C80: case 0x0D04: case 0x2015: case 0x2022:
        return placeholder;
    case 0x25CC:
        return dotted_circle;
    case 0x1CED:
        return accent;
    default:
        break;
    }
    if (among(c, 0x25FB, 0x25FE))
        return placeholder;
    if (among(c, 0xA8F2, 0xA8F7) || among(c, 0x1CE9, 0x1CEC) || among(c, 0x1CEE, 0x1CF1))
        return symbol;
    if (among(c, 0x1CE2, 0x1CE8))
        return accent;
    switch (syllabic) {
    case Syllabic::avagraha:
        return symbol;
    case Syllabic::bindu:
    case Syllabic::gemination_mark:
    case Syllabic::syllable_modifier:
    case Syllabic::visarga:
        return bindu;
    case Syllabic::brahmi_joining_number:
    case Syllabic::consonant_placeholder:
    case Syllabic::number:
    case Syllabic::number_joiner:
        return placeholder;
    case Syllabic::cantillation_mark:
        return accent;
    case Syllabic::consonant:
    case Syllabic::consonant_dead:
    case Syllabic::consonant_head_letter:
    case Syllabic::consonant_initial_postfixed:
        return consonant;
    case Syllabic::consonant_final:
    case Syllabic::consonant_medial:
    case Syllabic::consonant_subjoined:
    case Syllabic::consonant_succeeding_repha:
        return medial;
    case Syllabic::consonant_killer:
    case Syllabic::pure_killer:
    case Syllabic::vowel_dependent:
        return vowel_sign;
    case Syllabic::consonant_preceding_repha:
        return repha;
    case Syllabic::consonant_with_stacker:
        return stacked_consonant;
    case Syllabic::invisible_stacker:
    case Syllabic::virama:
        return virama;
    case Syllabic::joiner:
        return joiner;
    case Syllabic::non_joiner:
        return non_joiner;
    case Syllabic::nukta:
    case Syllabic::tone_mark:
        return nukta;
    case Syllabic::register_shifter:
        return register_shifter;
    case Syllabic::vowel:
    case Syllabic::vowel_independent:
        return vowel;
    default:
        return other;
    }
}

// Each script has its vowel signs above, below and after the base in an order
// of its own among the forms of consonants.
Position sign_position(char32_t c, Positional positional) {
    const auto block = c & ~char32_t{0x7F};
    enum { devanagari = 0x900, bengali = 0x980, gurmukhi = 0xA00, gujarati = 0xA80, oriya = 0xB00, tamil = 0xB80,
           telugu = 0xC00, kannada = 0xC80, malayalam = 0xD00 };
    switch (positional) {
    case Positional::left:
    case Positional::visual_order_left:
        return before_half_forms;
    case Positional::right:
    case Positional::bottom_and_right:
    case Positional::left_and_right:
    case Positional::top_and_bottom_and_right:
    case Positional::top_and_left_and_right:
    case Positional::top_and_right:
        if (block == devanagari)
            return after_below;
        if (block == telugu)
            return c <= 0x0C42 ? before_below : after_below;
        if (block == kannada)
            return c < 0x0CC3 || c > 0x0CD6 ? before_below : after_below;
        return after_all_forms;
    case Positional::top:
    case Positional::top_and_left:
        if (block == gurmukhi)
            return after_all_forms;
        if (block == oriya)
            return after_base;
        return block == telugu || block == kannada ? before_below : after_below;
    case Positional::bottom:
    case Positional::bottom_and_left:
    case Positional::top_and_bottom:
    case Positional::top_and_bottom_and_left:
        if (block == gurmukhi || block == gujarati || block == tamil || block == malayalam)
            return after_all_forms;
        return block == telugu || block == kannada ? before_below : after_below;
    case Positional::overstruck:
        return after_base;
    default:
        return at_end;
    }
}

constexpr bool one_of(const Item &item, std::initializer_list<Kind> kinds) {
    // A ligature is no longer what its first glyph was.
    if (item.ligated)
        return false;
    for (const auto kind : kinds)
        if (item.kind == kind)
            return true;
    return false;
}
// Letters that can be a base.
constexpr bool is_consonant(const Item &i) {
    return one_of(i, {consonant, stacked_consonant, ra, medial, vowel, placeholder, dotted_circle});
}
constexpr bool is_joiner(const Item &i) { return one_of(i, {joiner, non_joiner}); }
constexpr bool is_virama(const Item &i) { return one_of(i, {virama}); }
constexpr bool is_sign(const Item &i) { return i.kind == vowel_sign || i.kind == vowel_sign_after_bindu; }

void classify(Item &item) {
    const auto p = unicode::properties(item.character);
    const auto kind = kind_of(item.character, p.syllabic);
    item.kind = kind;
    if (kind == vowel_sign || kind == vowel_sign_after_bindu)
        item.position = item.character == 0x0A51 ? below_base : sign_position(item.character, p.positional);
    else if (kind == bindu || kind == accent || kind == symbol)
        item.position = item.character == 0x0B01 ? before_below : syllable_mark;
    else if (kind == consonant || kind == stacked_consonant || kind == ra || kind == medial || kind == vowel ||
             kind == placeholder || kind == dotted_circle)
        item.position = base_position;
    else
        item.position = at_end;
}

// The work on one run, with what the font has for it.
class IndicRun {
  public:
    explicit IndicRun(ShapingContext &context)
        : context_(context), items_(context.run.items), plan_(context.plan), rules_(rules_for(plan_.script())),
          // The tags of the first version, which has the virama before the
          // consonant in below-base forms.
          old_lookups_(!plan_.chosen_substitution_script().ends_with('2')),
          virama_glyph_(context.glyph(rules_.virama)), reph_(plan_.mask("rphf")), half_(plan_.mask("half")),
          below_(plan_.mask("blwf")), above_(plan_.mask("abvf")), after_(plan_.mask("pstf")),
          before_(plan_.mask("pref")), initial_(plan_.mask("init")) {}

    void reorder_first();
    void reorder_last();

  private:
    ShapingContext &context_;
    std::vector<Item> &items_;
    const ShapePlan &plan_;
    const Rules &rules_;
    const bool old_lookups_;
    const std::optional<GlyphId> virama_glyph_;
    const Mask reph_, half_, below_, above_, after_, before_, initial_;
    std::size_t start_ = 0, end_ = 0; // of the syllable

    bool forms(std::string_view feature, std::span<const GlyphId> glyphs) const {
        // Lookups of the second version must match without context, but fonts
        // for Malayalam do not keep to that.
        const bool strict = !old_lookups_ && rules_.script != tag("Mlym");
        return plan_.would_substitute(feature, glyphs, strict);
    }

    void place_consonants();
    void reorder_syllable();
    std::size_t find_base(bool &has_reph);
    void move_virama_back(std::size_t base);
    void place_marks_with_letters(std::size_t base);
    std::size_t sort(std::size_t base);
    void set_masks(std::size_t base);

    void finish_syllable();
    std::size_t find_base_again(bool &before_forms);
    void move_left_signs(std::size_t &base);
    void move_reph(std::size_t &base);
    std::size_t reph_target(std::size_t base) const;
    void move_before_form(std::size_t base);
};

// A consonant whose glyphs change below or after the base has its place there.
void IndicRun::place_consonants() {
    if (!virama_glyph_)
        return;
    for (auto &item : items_) {
        if (item.position != base_position)
            continue;
        // Some fonts have the pair in the order of the other version.
        const std::array<GlyphId, 3> glyphs{*virama_glyph_, item.glyph, *virama_glyph_};
        const auto pairs = std::span(glyphs);
        const auto has = [&](std::string_view feature) {
            return forms(feature, pairs.first(2)) || forms(feature, pairs.last(2));
        };
        if (has("blwf") || has("vatu"))
            item.position = below_base;
        else if (has("pstf") || has("pref"))
            item.position = after_form;
    }
}

std::size_t IndicRun::find_base(bool &has_reph) {
    using From = Rules::RephFrom;
    const auto skip_joiners = [&](std::size_t i) {
        while (i < end_ && is_joiner(items_[i]))
            ++i;
        return i;
    };
    auto limit = start_, base = end_;
    has_reph = false;
    if (reph_ && start_ + 3 <= end_ &&
        ((rules_.reph_from == From::virama && !is_joiner(items_[start_ + 2])) ||
         (rules_.reph_from == From::joiner && items_[start_ + 2].kind == joiner))) {
        const std::array<GlyphId, 3> glyphs{items_[start_].glyph, items_[start_ + 1].glyph, items_[start_ + 2].glyph};
        const auto sequence = std::span(glyphs);
        if (forms("rphf", sequence.first(2)) || (rules_.reph_from == From::joiner && forms("rphf", sequence))) {
            limit = skip_joiners(start_ + 2);
            base = start_;
            has_reph = true;
        }
    } else if (rules_.reph_from == From::character && items_[start_].kind == repha) {
        limit = skip_joiners(start_ + 1);
        base = start_;
        has_reph = true;
    }

    // The last consonant without a form below or after the base. A form below
    // may precede those after, but not follow them.
    bool below_seen = false;
    for (auto i = end_; i > limit;) {
        --i;
        if (is_consonant(items_[i])) {
            base = i;
            const auto position = items_[i].position;
            if (position != below_base && (position != after_form || below_seen))
                break;
            below_seen |= position == below_base;
        } else if (start_ < i && items_[i].kind == joiner && items_[i - 1].kind == virama) {
            break; // asks for a half form
        }
    }
    // Ra alone stays a letter.
    if (has_reph && base == start_ && limit - base <= 2)
        has_reph = false;
    return base;
}

// Fonts of the first version expect the virama behind the last consonant.
void IndicRun::move_virama_back(std::size_t base) {
    const bool single_virama = rules_.script == tag("Knda");
    for (auto i = base + 1; i < end_; ++i) {
        if (items_[i].kind != virama)
            continue;
        auto j = end_ - 1;
        while (j > i && !is_consonant(items_[j]) && !(single_virama && items_[j].kind == virama))
            --j;
        if (items_[j].kind != virama && j > i)
            move_item(items_, i, j);
        return;
    }
}

void IndicRun::place_marks_with_letters(std::size_t base) {
    std::uint8_t last = at_start;
    for (auto i = start_; i < end_; ++i) {
        auto &item = items_[i];
        if (one_of(item, {joiner, non_joiner, nukta, register_shifter, medial, virama})) {
            item.position = last;
            // The virama does not follow a sign that moves to the left.
            if (item.kind == virama && item.position == before_half_forms)
                for (auto j = i; j > start_; --j)
                    if (items_[j - 1].position != before_half_forms) {
                        item.position = items_[j - 1].position;
                        break;
                    }
        } else if (item.position != syllable_mark) {
            if (item.kind == vowel_sign_after_bindu && i > start_ && items_[i - 1].kind == bindu)
                items_[i - 1].position = item.position;
            last = item.position;
        }
    }
    // A consonant behind the base takes along what stands before it.
    auto owner = base;
    for (auto i = base + 1; i < end_; ++i) {
        if (is_consonant(items_[i])) {
            for (auto j = owner + 1; j < i; ++j)
                if (items_[j].position < syllable_mark)
                    items_[j].position = items_[i].position;
            owner = i;
        } else if (is_sign(items_[i])) {
            owner = i;
        }
    }
}

// Sorts the syllable by position and returns the new place of the base.
std::size_t IndicRun::sort(std::size_t base) {
    std::vector<std::size_t> order(end_ - start_);
    for (std::size_t i = 0; i < order.size(); ++i)
        order[i] = start_ + i;
    std::stable_sort(order.begin(), order.end(),
                     [&](auto a, auto b) { return items_[a].position < items_[b].position; });
    std::vector<Item> sorted;
    for (const auto i : order)
        sorted.push_back(items_[i]);
    std::copy(sorted.begin(), sorted.end(), iterator_at(items_, start_));

    base = end_;
    auto first_left = end_, last_left = end_;
    for (auto i = start_; i < end_; ++i) {
        if (items_[i].position == base_position) {
            base = i;
            break;
        }
        if (items_[i].position == before_half_forms) {
            first_left = std::min(first_left, i);
            last_left = i;
        }
    }
    // The last sign to the left is the outermost. Each keeps its own marks.
    if (first_left < last_left) {
        std::reverse(iterator_at(items_, first_left), iterator_at(items_, last_left + 1));
        std::reverse(order.begin() + static_cast<std::ptrdiff_t>(first_left - start_),
                     order.begin() + static_cast<std::ptrdiff_t>(last_left - start_) + 1);
        auto i = first_left;
        for (auto j = i; j <= last_left; ++j)
            if (is_sign(items_[j])) {
                std::reverse(iterator_at(items_, i), iterator_at(items_, j + 1));
                std::reverse(order.begin() + static_cast<std::ptrdiff_t>(i - start_),
                             order.begin() + static_cast<std::ptrdiff_t>(j - start_) + 1);
                i = j + 1;
            }
    }

    // Clusters behind the base join where glyphs changed places.
    constexpr std::size_t longest = 127;
    if (old_lookups_ || end_ - start_ > longest) {
        merge_clusters(items_, base, end_);
        return base;
    }
    std::vector<bool> done(order.size());
    for (auto i = base; i < end_; ++i) {
        auto least = i, most = i;
        for (auto j = i; !done[j - start_]; j = order[j - start_]) {
            done[j - start_] = true;
            least = std::min(least, j);
            most = std::max(most, j);
        }
        merge_clusters(items_, std::max(base, least), most + 1);
    }
    return base;
}

void IndicRun::set_masks(std::size_t base) {
    for (auto i = start_; i < end_ && items_[i].position == becomes_reph; ++i)
        items_[i].mask |= reph_;
    const auto before_base = half_ | (!old_lookups_ && rules_.below_forms_before_base ? below_ : 0);
    for (auto i = start_; i < std::min(base, end_); ++i)
        items_[i].mask |= before_base;
    for (auto i = base + 1; i < end_; ++i)
        items_[i].mask |= below_ | above_ | after_;

    // Ra also goes below half forms with the older fonts for Devanagari.
    if (old_lookups_ && rules_.script == tag("Deva"))
        for (auto i = start_; i + 1 < base; ++i)
            if (items_[i].kind == ra && items_[i + 1].kind == virama &&
                (i + 2 == base || items_[i + 2].kind != joiner)) {
                items_[i].mask |= below_;
                items_[i + 1].mask |= below_;
            }

    // Virama and ra that may turn into a form before the base.
    if (before_ && base + 2 < end_)
        for (auto i = base + 1; i + 1 < end_; ++i) {
            const std::array<GlyphId, 2> glyphs{items_[i].glyph, items_[i + 1].glyph};
            if (forms("pref", glyphs)) {
                items_[i].mask |= before_;
                items_[i + 1].mask |= before_;
                break;
            }
        }

    // ZWNJ keeps the letters before it from taking half forms, unless a
    // setting turned those on everywhere.
    const auto half_bits = half_ & ~plan_.initial_mask();
    for (auto i = start_ + 1; i < end_; ++i) {
        if (!is_joiner(items_[i]))
            continue;
        const bool stops = items_[i].kind == non_joiner;
        auto j = i;
        do {
            --j;
            if (stops)
                items_[j].mask &= ~half_bits;
        } while (j > start_ && !is_consonant(items_[j]));
    }
}

void IndicRun::reorder_syllable() {
    // An old spelling in Kannada: ra, virama and joiner stand for ra, joiner
    // and virama.
    if (rules_.script == tag("Knda") && start_ + 3 <= end_ && one_of(items_[start_], {ra}) &&
        one_of(items_[start_ + 1], {virama}) && one_of(items_[start_ + 2], {joiner})) {
        merge_clusters(items_, start_ + 1, start_ + 3);
        std::swap(items_[start_ + 1], items_[start_ + 2]);
    }
    bool has_reph;
    auto base = find_base(has_reph);
    for (auto i = start_; i < base; ++i)
        items_[i].position = std::min<std::uint8_t>(half_form, items_[i].position);
    if (base < end_)
        items_[base].position = base_position;
    if (has_reph)
        items_[start_].position = becomes_reph;
    if (old_lookups_)
        move_virama_back(base);
    place_marks_with_letters(base);
    set_masks(sort(base));
}

void IndicRun::reorder_first() {
    place_consonants();
    insert_dotted_circles(context_, broken_cluster, dotted_circle, at_end, repha);
    for (start_ = 0; start_ < items_.size(); start_ = end_) {
        end_ = syllable_end(items_, start_);
        const auto type = syllable_type(items_[start_]);
        if (type != symbol_cluster && type != no_syllable)
            reorder_syllable();
    }
}

std::size_t IndicRun::find_base_again(bool &before_forms) {
    auto base = start_;
    while (base < end_ && items_[base].position < base_position)
        ++base;
    if (base < end_) {
        if (before_forms && base + 1 < end_) {
            const auto candidate = std::find_if(iterator_at(items_, base + 1), iterator_at(items_, end_),
                                                [&](const Item &i) { return i.mask & before_; });
            if (candidate != iterator_at(items_, end_) &&
                !(candidate->substituted && candidate->ligated && !candidate->multiplied)) {
                // It did not turn into one, so it is the base itself.
                base = static_cast<std::size_t>(candidate - items_.begin());
                while (base < end_ && is_virama(items_[base]))
                    ++base;
                if (base < end_)
                    items_[base].position = base_position;
                before_forms = false;
                if (base == end_)
                    return base;
            }
        }
        // In Malayalam a consonant that did not go below is a new base.
        if (rules_.script == tag("Mlym"))
            for (auto i = base + 1; i < end_; ++i) {
                while (i < end_ && is_joiner(items_[i]))
                    ++i;
                if (i == end_ || !is_virama(items_[i]))
                    break;
                ++i;
                while (i < end_ && is_joiner(items_[i]))
                    ++i;
                if (i < end_ && is_consonant(items_[i]) && items_[i].position == below_base) {
                    base = i;
                    items_[base].position = base_position;
                }
            }
        if (start_ < base && items_[base].position > base_position)
            --base;
    } else if (start_ < base && one_of(items_[base - 1], {joiner})) {
        --base;
    }
    if (base < end_)
        while (start_ < base && one_of(items_[base], {nukta, virama}))
            --base;
    return base;
}

// Signs to the left come closer to the base: behind the last virama that
// shows, as half forms stand together with the base.
void IndicRun::move_left_signs(std::size_t &base) {
    if (start_ + 1 >= end_ || start_ >= base)
        return;
    auto target = base == end_ ? base - 2 : base - 1;
    // Tamil and Malayalam have no half forms.
    if (rules_.script != tag("Mlym") && rules_.script != tag("Taml")) {
        for (;; --target) {
            while (target > start_ && !one_of(items_[target], {vowel_sign, vowel_sign_after_bindu, virama}))
                --target;
            if (!is_virama(items_[target]) || items_[target].position == before_half_forms) {
                target = start_;
                break;
            }
            // Before a joiner the virama does not count.
            if (target + 1 >= end_ || items_[target + 1].kind != joiner || target == start_)
                break;
        }
    }
    if (start_ < target && items_[target].position != before_half_forms) {
        for (auto i = target; i > start_; --i)
            if (items_[i - 1].position == before_half_forms) {
                if (i - 1 < base && base <= target)
                    --base;
                move_item(items_, i - 1, target);
                merge_clusters(items_, target, std::min(end_, base + 1));
                --target;
            }
        return;
    }
    for (auto i = start_; i < base; ++i)
        if (items_[i].position == before_half_forms) {
            merge_clusters(items_, i, std::min(end_, base + 1));
            return;
        }
}

std::size_t IndicRun::reph_target(std::size_t base) const {
    // Behind the first virama that shows before the base.
    auto target = start_ + 1;
    while (target < base && !is_virama(items_[target]))
        ++target;
    const bool shown = target < base;
    if (shown && target + 1 < base && is_joiner(items_[target + 1]))
        ++target;
    if (shown)
        return target;

    const auto past_base = [&](const auto &stop) {
        auto i = base;
        while (i + 1 < end_ && !stop(items_[i + 1].position))
            ++i;
        return i;
    };
    if (rules_.reph == after_base && base < end_)
        return past_base([](std::uint8_t p) { return p > after_base; });
    if (rules_.reph == after_below && base < end_)
        return past_base([](std::uint8_t p) { return p == after_form || p == after_all_forms || p == syllable_mark; });

    // At the end, but inside a virama that ends a vowel sign.
    target = end_ - 1;
    while (target > start_ && items_[target].position == syllable_mark)
        --target;
    if (is_virama(items_[target]))
        for (auto i = base + 1; i < target; ++i)
            if (is_sign(items_[i]))
                --target;
    return target;
}

void IndicRun::move_reph(std::size_t &base) {
    const auto &first = items_[start_];
    // A pair moves once it is a ligature, a character of its own unless it is.
    if (start_ + 1 >= end_ || first.position != becomes_reph ||
        (first.kind == repha) == (first.ligated && !first.multiplied))
        return;
    const auto target = reph_target(base);
    merge_clusters(items_, start_, target + 1);
    move_item(items_, start_, target);
    if (start_ < base && base <= target)
        --base;
}

// The form of ra that is drawn before the base.
void IndicRun::move_before_form(std::size_t base) {
    for (auto i = base + 1; i < end_; ++i) {
        if (!(items_[i].mask & before_))
            continue;
        if (!items_[i].ligated || items_[i].multiplied)
            return;
        auto target = base;
        if (rules_.script != tag("Mlym") && rules_.script != tag("Taml"))
            while (target > start_ && !one_of(items_[target - 1], {vowel_sign, vowel_sign_after_bindu, virama}))
                --target;
        if (target > start_ && is_virama(items_[target - 1]) && target < end_ && is_joiner(items_[target]))
            ++target;
        merge_clusters(items_, target, i + 1);
        move_item(items_, i, target);
        return;
    }
}

void IndicRun::finish_syllable() {
    // A virama that split off a ligature again is one all the same.
    for (auto i = start_; i < end_; ++i)
        if (auto &item = items_[i]; item.glyph == virama_glyph_ && item.ligated && item.multiplied) {
            item.kind = virama;
            item.ligated = item.multiplied = false;
        }
    bool before_forms = before_ != 0;
    auto base = find_base_again(before_forms);
    move_left_signs(base);
    move_reph(base);
    if (before_forms && base + 1 < end_)
        move_before_form(base);

    if (items_[start_].position == before_half_forms) {
        const auto inside_word = [](const Item &i) {
            return i.category == unicode::Category::format || i.category == unicode::Category::unassigned ||
                   i.category == unicode::Category::private_use || i.category == unicode::Category::surrogate ||
                   i.mark() ||
                   (i.category >= unicode::Category::lowercase_letter &&
                    i.category <= unicode::Category::uppercase_letter);
        };
        if (start_ == 0 || !inside_word(items_[start_ - 1]))
            items_[start_].mask |= initial_;
    }
}

void IndicRun::reorder_last() {
    for (start_ = 0; start_ < items_.size(); start_ = end_) {
        end_ = syllable_end(items_, start_);
        finish_syllable();
    }
}

class IndicShaper : public ScriptShaper {
  public:
    IndicShaper() {
        zero_marks = ZeroMarks::never;
        places_marks = false;
        normalization = Normalization::split_first;
    }

  private:
    void list_features(ShapePlan &plan) const override {
        constexpr unsigned flags = sees_joiners | within_syllable;
        plan.pause([](ShapingContext &c) { grammar().split(c.run.items); });
        plan.enable("locl", within_syllable);
        plan.enable("ccmp", within_syllable);
        plan.pause([](ShapingContext &c) { IndicRun(c).reorder_first(); });
        // The forms of consonants, one feature after the other.
        for (const auto &[feature, on] :
             {std::pair{"nukt", everywhere}, {"akhn", everywhere}, {"rphf", FeatureFlags{}}, {"rkrf", everywhere},
              {"pref", FeatureFlags{}}, {"blwf", FeatureFlags{}}, {"abvf", FeatureFlags{}}, {"half", FeatureFlags{}},
              {"pstf", FeatureFlags{}}, {"vatu", everywhere}, {"cjct", everywhere}}) {
            plan.add(feature, flags | on);
            plan.pause();
        }
        plan.pause([](ShapingContext &c) { IndicRun(c).reorder_last(); });
        plan.add("init", flags);
        for (const auto *feature : {"pres", "abvs", "blws", "psts", "haln"})
            plan.enable(feature, flags);
    }

    void override_features(ShapePlan &plan) const override { plan.disable("liga"); }

    void prepare_text(ShapingContext &context) const override { separate_lookalike_vowels(context); }

    std::optional<std::pair<char32_t, char32_t>> decompose(const ShapingContext &, char32_t c) const override {
        // Letters that fonts draw as one.
        if (c == 0x0931 || c == 0x09DC || c == 0x09DD || c == 0x0B94)
            return std::nullopt;
        return unicode::decompose(c);
    }

    std::optional<char32_t> compose(const ShapingContext &, char32_t a, char32_t b) const override {
        // The parts of a vowel sign stay apart.
        if (unicode::properties(a).mark())
            return std::nullopt;
        constexpr char32_t bengali_ya = 0x09AF, bengali_nukta = 0x09BC, bengali_yya = 0x09DF;
        if (a == bengali_ya && b == bengali_nukta)
            return bengali_yya;
        return unicode::compose(a, b);
    }

    void set_masks(ShapingContext &context) const override {
        for (auto &item : context.run.items)
            classify(item);
    }
};

} // namespace

const ScriptShaper &indic_shaper() {
    static const IndicShaper shaper;
    return shaper;
}

} // namespace glyphometry::layout
