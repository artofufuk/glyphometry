#pragma once

#include "script_shaper.hpp"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace glyphometry::layout {

// Splits text into syllables by the kinds of its characters. A grammar names
// the kinds, then parts made of them, then the syllables. Patterns are
// written like regular expressions over names:
//
//   consonant = "C ZWJ? N?", syllable = "consonant (H consonant)* (M | H)?"
//
// The longest syllable that fits is taken, of equally long ones the first.
class SyllableGrammar {
  public:
    struct Name {
        std::string_view name;
        std::uint8_t kind;
    };
    struct Pattern {
        std::string_view name, text;
    };
    // Syllables are numbered from zero in their order. `any` stands for a
    // character of any kind.
    SyllableGrammar(std::initializer_list<Name> kinds, std::initializer_list<Pattern> parts,
                    std::initializer_list<std::string_view> syllables);

    // Writes Item::syllable from Item::kind: the number of the syllable in the
    // low four bits, and a count in the high ones that tells neighbours apart.
    void split(std::vector<Item> &items) const;

  private:
    static constexpr std::uint16_t dead = 0xFFFF;
    static constexpr std::size_t kind_count = 64;
    struct State {
        std::uint16_t next[kind_count];
        std::uint8_t accepts; // the syllable that may end here, or no_syllable
    };
    static constexpr std::uint8_t no_syllable = 0xFF;
    std::vector<State> states_;
};

constexpr unsigned syllable_type(const Item &item) { return item.syllable & 0x0F; }

// The end of the syllable that starts at an item.
std::size_t syllable_end(const std::vector<Item> &items, std::size_t start);

// Puts a dotted circle under the marks of syllables that lack a base. It goes
// behind an item of the kind `after` at the start of the syllable.
void insert_dotted_circles(ShapingContext &context, unsigned broken_type, std::uint8_t kind, std::uint8_t position,
                           std::optional<std::uint8_t> after = std::nullopt);

// Some vowel letters look like another with a vowel sign. A dotted circle
// keeps such pairs apart, as in other text engines.
void separate_lookalike_vowels(ShapingContext &context);

// Moves the item at `from` to `to`, and those between by one.
void move_item(std::vector<Item> &items, std::size_t from, std::size_t to);

} // namespace glyphometry::layout
