#include "fallback.hpp"

#include <algorithm>
#include <array>
#include <optional>

namespace glyphometry::layout {

using unicode::Category;

void size_missing_spaces(const ShapingContext &context, Direction direction, std::vector<Position> &positions) {
    const auto &font = context.font;
    const auto em = static_cast<std::int32_t>(font.units_per_em);
    const auto part = [&](std::int32_t divisor) { return (em + divisor / 2) / divisor; };
    const auto as_wide_as = [&](std::u32string_view samples) -> std::optional<std::int32_t> {
        for (const auto c : samples)
            if (const auto glyph = context.glyph(c))
                return horizontal(direction) ? font.advance(*glyph)
                                             : -(font.vertical_advance ? font.vertical_advance(*glyph) : em);
        return std::nullopt;
    };
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const auto &item = context.run.items[i];
        if (!item.missing_space || item.ligated)
            continue;
        auto &advance = horizontal(direction) ? positions[i].x_advance : positions[i].y_advance;
        const auto sign = horizontal(direction) ? 1 : -1;
        switch (item.character) {
        case 0x2000: case 0x2002: advance = sign * part(2); break;
        case 0x2001: case 0x2003: case 0x3000: advance = sign * em; break;
        case 0x2004: advance = sign * part(3); break;
        case 0x2005: advance = sign * part(4); break;
        case 0x2006: advance = sign * part(6); break;
        case 0x2007: advance = as_wide_as(U"0123456789").value_or(advance); break;
        case 0x2008: advance = as_wide_as(U".,").value_or(advance); break;
        case 0x2009: advance = sign * part(5); break;
        case 0x200A: advance = sign * part(16); break;
        case 0x202F: advance /= 2; break;
        case 0x205F: advance = sign * (em * 4 / 18); break;
        default: break; // as wide as the space
        }
    }
}

KernTable::KernTable(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 4)
        return;
    const Bytes b{bytes};
    const bool apple = b.u16(0) == 1 && b.u16(2) == 0;
    if (!apple && b.u16(0) != 0)
        return; // no version anyone has defined
    const std::size_t count = apple ? b.u32(4) : b.u16(2);
    std::size_t at = apple ? 8 : 4;
    for (std::size_t i = 0; i < count && at + 8 <= b.size(); ++i) {
        Subtable s{b.tail(at), apple ? std::size_t{8} : 6, 0, true, false};
        std::size_t length;
        bool applies = true;
        if (apple) {
            length = b.u32(at);
            const auto coverage = b.u8(at + 4);
            s.format = b.u8(at + 5);
            s.horizontal = !(coverage & 0x80);
            s.cross_stream = coverage & 0x40;
            applies = !(coverage & 0x20); // variation
        } else {
            length = b.u16(at + 2);
            s.format = b.u8(at + 4);
            const auto coverage = b.u8(at + 5);
            s.horizontal = coverage & 1;
            s.cross_stream = coverage & 4;
            // A long table of pairs overflows its length.
            if (i + 1 == count || (s.format == 0 && length < 14 + std::size_t{b.u16(at + 6)} * 6))
                length = b.size() - at;
        }
        places_across_ = places_across_ || s.cross_stream;
        has_machine_ = has_machine_ || (apple && s.format == 1);
        if (applies && (s.format == 0 || s.format == 2 || s.format == 3))
            subtables_.push_back(s);
        if (length < s.header)
            break;
        at += length;
    }
}

std::int32_t KernTable::pair(const Subtable &s, GlyphId first, GlyphId second) {
    const auto &b = s.data;
    if (s.format == 0) {
        const auto records = s.header + 8;
        const auto stored = (b.size() - std::min(b.size(), records)) / 6;
        std::size_t low = 0, high = std::min<std::size_t>(b.u16(s.header), stored);
        const auto key = std::uint32_t{first} << 16 | second;
        while (low < high) {
            const auto middle = (low + high) / 2, at = records + middle * 6;
            const auto found = b.u32(at);
            if (found == key)
                return b.i16(at + 4);
            (found < key ? low : high) = found < key ? middle + 1 : middle;
        }
        return 0;
    }
    if (s.format == 2) {
        // Classes are byte offsets already, the first counted from the table.
        const auto class_of = [&](std::size_t field, GlyphId glyph, std::size_t missing) -> std::size_t {
            const std::size_t table = b.u16(field), start = b.u16(table), count = b.u16(table + 2);
            return glyph >= start && glyph - start < count ? b.u16(table + 4 + (glyph - start) * 2) : missing;
        };
        const std::size_t array = b.u16(s.header + 6);
        const auto at = class_of(s.header + 2, first, array) + class_of(s.header + 4, second, 0);
        return at >= array && at + 2 <= b.size() ? b.i16(at) : 0;
    }
    // Format 3: one-byte classes.
    const std::size_t glyphs = b.u16(s.header), values = b.u8(s.header + 2), left = b.u8(s.header + 3),
                      right = b.u8(s.header + 4);
    if (first >= glyphs || second >= glyphs)
        return 0;
    const auto value = s.header + 6, first_class = value + values * 2, second_class = first_class + glyphs;
    const std::size_t row = b.u8(first_class + first), column = b.u8(second_class + second);
    if (row >= left || column >= right)
        return 0;
    const std::size_t index = b.u8(second_class + glyphs + row * right + column);
    return index < values ? b.i16(value + index * 2) : 0;
}

void KernTable::apply(GlyphRun &run, Mask feature, Direction direction, std::vector<Position> &positions) const {
    const auto &items = run.items;
    // Marks do not take part, and joiners do not come between.
    const auto takes_part = [&](std::size_t i) {
        return items[i].glyph_class != mark_glyph && (!items[i].ignorable);
    };
    for (const auto &s : subtables_) {
        if (s.horizontal != horizontal(direction))
            continue;
        std::optional<std::size_t> last;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (!takes_part(i))
                continue;
            run.spend();
            if (last && items[*last].mask & feature && items[i].mask & feature) {
                // Pairs are listed in visual order.
                const bool turned = backward(direction);
                const auto value = turned ? pair(s, items[i].glyph, items[*last].glyph)
                                          : pair(s, items[*last].glyph, items[i].glyph);
                auto &a = positions[turned ? i : *last], &b = positions[turned ? *last : i];
                const auto half = value >> 1, rest = value - half;
                if (s.cross_stream) {
                    if (value)
                        (s.horizontal ? b.y_offset : b.x_offset) = value;
                } else if (s.horizontal) {
                    a.x_advance += half;
                    b.x_advance += rest;
                    b.x_offset += rest;
                } else {
                    a.y_advance += half;
                    b.y_advance += rest;
                    b.y_offset += rest;
                }
            }
            last = i;
        }
    }
}

namespace {

// Canonical combining classes that say where a mark stands.
enum Place : std::uint8_t {
    attached_below_left = 200, attached_below = 202, attached_above = 214, attached_above_right = 216,
    below_left = 218, below = 220, below_right = 222, left = 224, right = 226, above_left = 228, above = 230,
    above_right = 232, double_below = 233, double_above = 234
};

std::uint8_t place_of(char32_t c, std::uint8_t combining_class) {
    if (combining_class >= attached_below_left)
        return combining_class;
    if (c >= 0x0E00 && c <= 0x0EFF && !combining_class) { // Thai and Lao vowels
        if (c == 0x0E31 || (c >= 0x0E34 && c <= 0x0E37) || c == 0x0E47 || (c >= 0x0E4C && c <= 0x0E4E))
            return above_right;
        if (c == 0x0EB1 || (c >= 0x0EB4 && c <= 0x0EB7) || c == 0x0EBB || c == 0x0ECC || c == 0x0ECD)
            return above;
        return c == 0x0EBC ? below : combining_class;
    }
    if (c == 0x0E3A)
        return below_right;
    switch (unicode::properties(c).combining_class) {
    case 10: case 11: case 12: case 13: case 14: case 15: case 16: case 17: case 18: case 20: case 22:
        return below; // Hebrew points
    case 19: case 25:
        return above_left;
    case 23:
        return attached_above;
    case 24:
        return above_right;
    case 26:
        return above;
    case 27: case 28: case 30: case 31: case 33: case 34: case 35: case 36:
        return above; // Arabic and Syriac
    case 29: case 32:
        return below;
    case 103:
        return below_right;
    case 107:
        return above_right;
    case 118: case 129: case 132:
        return below;
    case 122: case 130:
        return above;
    case 220:
        return below;
    case 230:
        return above;
    default:
        return combining_class;
    }
}

// The space that a base and the marks around it take, with y upwards.
struct Extent {
    std::int32_t left, right, bottom, top;
};

// Moves a mark to its place around the extent, which then takes it in.
void place_mark(Place place, Direction direction, std::int32_t gap, const Extent &mark, Extent &around, Position &p) {
    const auto width = mark.right - mark.left;
    p.x_offset = p.y_offset = 0;
    switch (place) {
    case double_below:
    case double_above:
        p.x_offset = (direction == Direction::right_to_left ? around.left : around.right) - width / 2 - mark.left;
        break;
    case attached_below_left:
    case below_left:
    case above_left:
        p.x_offset = around.left - mark.left;
        break;
    case attached_above_right:
    case below_right:
    case above_right:
        p.x_offset = around.right - width - mark.left;
        break;
    default:
        p.x_offset = around.left + (around.right - around.left - width) / 2 - mark.left;
    }
    const auto height = mark.top - mark.bottom;
    switch (place) {
    case double_below:
    case below_left:
    case below:
    case below_right:
        around.bottom -= gap;
        [[fallthrough]];
    case attached_below_left:
    case attached_below:
        p.y_offset = around.bottom - mark.top;
        if (p.y_offset > 0) { // a mark below never moves up
            around.bottom -= p.y_offset;
            p.y_offset = 0;
        }
        around.bottom -= height;
        break;
    case double_above:
    case above_left:
    case above:
    case above_right:
        around.top += gap;
        [[fallthrough]];
    case attached_above:
    case attached_above_right:
        p.y_offset = around.top - mark.bottom;
        if (p.y_offset <= 0) { // and one above moves down only half way
            const auto back = -p.y_offset / 2;
            around.top += back;
            p.y_offset += back;
        }
        around.top += height;
        break;
    default:
        break;
    }
}

} // namespace

void sort_by_place(std::vector<Item> &items) {
    for (auto &item : items)
        if (item.category == Category::nonspacing_mark)
            item.combining_class = place_of(item.character, item.combining_class);
}

void place_marks(const ShapingContext &context, Direction direction, std::vector<Position> &positions) {
    const auto &items = context.run.items;
    const auto &font = context.font;
    const auto extent_of = [&](std::size_t i) -> std::optional<Extent> {
        if (!font.box)
            return std::nullopt;
        const auto box = font.box(items[i].glyph).value_or(GlyphBox{});
        return Extent{box.x_min, box.x_max, box.y_min, box.y_max};
    };
    const auto gap = static_cast<std::int32_t>(font.units_per_em) / 16;
    const bool forward = !backward(direction);
    for (std::size_t base = 0, end; base < items.size(); base = end) {
        for (end = base + 1; end < items.size() && (items[end].mark() || items[end].ignorable);)
            ++end;
        if (items[base].mark() || end == base + 1)
            continue;
        auto extent = extent_of(base);
        if (!extent) {
            for (auto i = base + 1; i < end; ++i)
                if (items[i].category == Category::nonspacing_mark)
                    positions[i].x_advance = positions[i].y_advance = 0;
            continue;
        }
        extent->bottom += positions[base].y_offset;
        extent->top += positions[base].y_offset;
        extent->left = 0; // marks center over the advance
        extent->right = font.advance(items[base].glyph);
        // Offsets that take a mark back to the origin of its base.
        std::int32_t x = 0, y = 0;
        if (forward) {
            x -= positions[base].x_advance;
            y -= positions[base].y_advance;
        }
        auto component = *extent, around = *extent;
        unsigned last_class = 0;
        std::optional<unsigned> last_component;
        for (auto i = base + 1; i < end; ++i) {
            const auto &mark = items[i];
            auto &p = positions[i];
            if (!mark.combining_class) {
                const int sign = forward ? -1 : 1;
                x += sign * p.x_advance;
                y += sign * p.y_advance;
                continue;
            }
            const auto &under = items[base];
            if (under.components > 1) {
                // A share of the ligature for each of its components.
                const auto place = under.ligature && under.ligature == mark.ligature && mark.component
                                       ? std::min(mark.component, under.components) - 1
                                       : under.components - 1;
                if (last_component != place) {
                    last_component = place;
                    last_class = 0;
                    component = *extent;
                    const auto count = static_cast<std::int32_t>(under.components);
                    const auto slot = static_cast<std::int32_t>(direction == Direction::right_to_left
                                                                    ? under.components - 1 - place
                                                                    : place);
                    component.left += slot * (extent->right - extent->left) / count;
                    component.right = component.left + (extent->right - extent->left) / count;
                }
            }
            if (last_class != mark.combining_class) {
                last_class = mark.combining_class;
                around = component;
            }
            if (const auto own = extent_of(i))
                place_mark(static_cast<Place>(mark.combining_class), direction, gap, *own, around, p);
            p.x_advance = p.y_advance = 0;
            p.x_offset += x;
            p.y_offset += y;
        }
    }
}

} // namespace glyphometry::layout
