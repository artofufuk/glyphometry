#pragma once

#include "script_shaper.hpp"

#include <string_view>
#include <vector>

namespace glyphometry::layout {

// Gives an item its character and the properties that come with it. The
// cluster, mask and glyph stay.
void set_character(Item &item, char32_t c);

// One item for each character, with graphemes marked and their clusters joined.
std::vector<Item> read_text(std::u32string_view text);

// The script of the first character that belongs to a single one, or common.
Tag script_of(std::u32string_view text);

// Turns text around if it runs against the direction of its script, so that
// lookups see it in the order they were made for. Returns the new direction.
Direction to_native_direction(std::vector<Item> &items, Tag script, Direction direction);

// Turns the items around, but keeps each grapheme in its order.
void reverse_graphemes(std::vector<Item> &items);

// Composes or splits characters into those that the font has, sorts marks and
// gives every item its glyph.
void normalize(ShapingContext &context);

// Combining classes changed so that marks sort in the order that fonts expect.
std::uint8_t reordered_class(char32_t c, std::uint8_t canonical);

} // namespace glyphometry::layout
