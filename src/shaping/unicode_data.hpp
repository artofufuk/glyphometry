#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

// Character properties from the Unicode Character Database, as text shaping
// needs them. experiments/unicode/tables.py writes the tables; the order of
// the enumerators is the order of its lists.

namespace glyphometry::unicode {

enum class Category : std::uint8_t {
    unassigned, control, format, private_use, surrogate,
    lowercase_letter, modifier_letter, other_letter, titlecase_letter, uppercase_letter,
    spacing_mark, enclosing_mark, nonspacing_mark,
    decimal_number, letter_number, other_number,
    connector_punctuation, dash_punctuation, close_punctuation, final_punctuation,
    initial_punctuation, other_punctuation, open_punctuation,
    currency_symbol, modifier_symbol, math_symbol, other_symbol,
    line_separator, paragraph_separator, space_separator
};

enum class Joining : std::uint8_t { none, left, right, dual, alaph, dalath_rish, transparent };

enum class Syllabic : std::uint8_t {
    other, avagraha, bindu, brahmi_joining_number, cantillation_mark, consonant, consonant_dead, consonant_final,
    consonant_head_letter, consonant_initial_postfixed, consonant_killer, consonant_medial, consonant_placeholder,
    consonant_preceding_repha, consonant_prefixed, consonant_subjoined, consonant_succeeding_repha,
    consonant_with_stacker, gemination_mark, invisible_stacker, joiner, modifying_letter, non_joiner, nukta, number,
    number_joiner, pure_killer, register_shifter, reordering_killer, syllable_modifier, tone_letter, tone_mark,
    virama, visarga, vowel, vowel_dependent, vowel_independent
};

enum class Positional : std::uint8_t {
    none, bottom, bottom_and_left, bottom_and_right, left, left_and_right, overstruck, right, top, top_and_bottom,
    top_and_bottom_and_left, top_and_bottom_and_right, top_and_left, top_and_left_and_right, top_and_right,
    visual_order_left
};

enum class Bidi : std::uint8_t {
    L, R, AL, EN, ES, ET, AN, CS, NSM, BN, B, S, WS, ON, LRE, LRO, RLE, RLO, PDF, LRI, RLI, FSI, PDI
};

// A four letter code such as an ISO 15924 script or an OpenType tag.
using Tag = std::uint32_t;
constexpr Tag tag(std::string_view text) {
    Tag out = 0;
    for (std::size_t i = 0; i < 4; ++i)
        out = out << 8 | static_cast<std::uint8_t>(i < text.size() ? text[i] : ' ');
    return out;
}

constexpr Tag common = tag("Zyyy"), inherited = tag("Zinh"), unknown = tag("Zzzz");

struct Properties {
    Category category;
    std::uint8_t combining_class; // canonical
    Joining joining;
    Tag script;
    Syllabic syllabic;
    Positional positional;
    Bidi bidi;
    bool default_ignorable; // without the Hangul fillers, which are drawn
    bool extended_pictographic;
    bool grapheme_extend; // Other_Grapheme_Extend

    bool mark() const {
        return category == Category::nonspacing_mark || category == Category::spacing_mark ||
               category == Category::enclosing_mark;
    }
    bool letter() const { return category >= Category::lowercase_letter && category <= Category::uppercase_letter; }
};

[[nodiscard]] Properties properties(char32_t c);

// One step of the canonical decomposition, Hangul syllables included. The
// second character is zero when there is none.
[[nodiscard]] std::optional<std::pair<char32_t, char32_t>> decompose(char32_t c);
[[nodiscard]] std::optional<char32_t> compose(char32_t a, char32_t b);

// The character with the mirrored shape, or the character itself.
[[nodiscard]] char32_t mirrored(char32_t c);

struct PairedBracket {
    char32_t other;
    bool opens;
};
[[nodiscard]] std::optional<PairedBracket> paired_bracket(char32_t c);

// Whether text of a script runs from right to left.
[[nodiscard]] bool right_to_left(Tag script);

constexpr bool variation_selector(char32_t c) {
    return (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xE0100 && c <= 0xE01EF);
}

} // namespace glyphometry::unicode
