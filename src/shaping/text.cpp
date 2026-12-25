#include "text.hpp"

#include "positioning.hpp"

#include <algorithm>

namespace glyphometry::layout {

using unicode::Category;
using unicode::tag;

namespace {

constexpr char32_t zero_width_non_joiner = 0x200C, zero_width_joiner = 0x200D, grapheme_joiner = 0x034F;

constexpr bool between(char32_t c, char32_t first, char32_t last) { return c >= first && c <= last; }
constexpr bool regional_indicator(char32_t c) { return between(c, 0x1F1E6, 0x1F1FF); }

// Ignorable characters that fonts have lookups for all the same: Mongolian
// variation selectors, tags and the combining grapheme joiner.
constexpr bool seen_by_lookups(char32_t c) {
    return between(c, 0x180B, 0x180D) || c == 0x180F || between(c, 0xE0020, 0xE007F) || c == grapheme_joiner;
}

} // namespace

void set_character(Item &item, char32_t c) {
    const auto p = unicode::properties(c);
    item.character = c;
    item.category = p.category;
    item.ignorable = p.default_ignorable;
    item.non_joiner = c == zero_width_non_joiner;
    item.joiner = c == zero_width_joiner;
    item.hidden = item.ignorable && seen_by_lookups(c);
    item.combining_class = p.mark() ? reordered_class(c, p.combining_class) : std::uint8_t{0};
    item.continuation = p.mark() || (p.grapheme_extend && c != zero_width_non_joiner);
}

std::vector<Item> read_text(std::u32string_view text) {
    std::vector<Item> items(text.size());
    bool joined = false; // to the pictograph before, by ZWJ
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = text[i];
        auto &item = items[i];
        item.cluster = i;
        set_character(item, c);
        const bool pictograph_follows_joiner = joined && unicode::properties(c).extended_pictographic;
        const bool completes_flag = i > 0 && regional_indicator(c) && regional_indicator(text[i - 1]) &&
                                    !items[i - 1].continuation;
        constexpr char32_t lightest_skin = 0x1F3FB, darkest_skin = 0x1F3FF;
        item.continuation |= item.joiner || pictograph_follows_joiner || completes_flag ||
                             between(c, lightest_skin, darkest_skin);
        joined = item.joiner;
    }
    for (std::size_t start = 0, end; start < items.size(); start = end) {
        for (end = start + 1; end < items.size() && items[end].continuation;)
            ++end;
        merge_clusters(items, start, end);
    }
    return items;
}

Tag script_of(std::u32string_view text) {
    for (const auto c : text)
        if (const auto script = unicode::properties(c).script;
            script != unicode::common && script != unicode::inherited && script != unicode::unknown)
            return script;
    return unicode::common;
}

void reverse_graphemes(std::vector<Item> &items) {
    for (std::size_t start = 0, end; start < items.size(); start = end) {
        for (end = start + 1; end < items.size() && items[end].continuation;)
            ++end;
        merge_clusters(items, start, end);
        std::reverse(iterator_at(items, start), iterator_at(items, end));
    }
    std::reverse(items.begin(), items.end());
}

Direction to_native_direction(std::vector<Item> &items, Tag script, Direction direction) {
    if (!horizontal(direction)) {
        if (direction == Direction::top_to_bottom)
            return direction;
        reverse_graphemes(items);
        return Direction::top_to_bottom;
    }
    // Written both ways.
    for (const auto both : {tag("Hung"), tag("Ital"), tag("Runr"), tag("Tfng")})
        if (script == both)
            return direction;
    auto native = unicode::right_to_left(script) ? Direction::right_to_left : Direction::left_to_right;
    if (native == Direction::right_to_left && direction == Direction::left_to_right) {
        // Numbers run from left to right in every script.
        const auto number = [](const Item &i) {
            return i.category == Category::decimal_number || regional_indicator(i.character);
        };
        const auto letter = [](const Item &i) {
            return i.category >= Category::lowercase_letter && i.category <= Category::uppercase_letter;
        };
        if (std::any_of(items.begin(), items.end(), number) && std::none_of(items.begin(), items.end(), letter))
            native = Direction::left_to_right;
    }
    if (native != direction)
        reverse_graphemes(items);
    return native;
}

} // namespace glyphometry::layout
