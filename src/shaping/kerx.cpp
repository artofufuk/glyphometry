#include "kerx.hpp"

#include "aat.hpp"

#include <glyphometry/font.hpp>

#include <array>

namespace glyphometry::layout {
namespace {

using namespace aat;
using Attachment = Position::Attachment;

constexpr std::size_t header_size = 12;

struct Subtable {
    Bytes data; // with its header
    bool cross_stream;
    std::size_t tuples;

    // A value, or the first of a tuple that varies; the default is first.
    std::int32_t value(std::size_t at) const {
        const auto stored = data.i16(at);
        return tuples ? data.i16(static_cast<std::uint16_t>(stored)) : stored;
    }
};

struct Run {
    GlyphRun &glyphs;
    std::vector<Position> &positions;
    Mask kerning;
    Direction direction;
};

std::int32_t listed_pair(const Subtable &s, GlyphId first, GlyphId second) {
    constexpr std::size_t records = header_size + 16, record = 6;
    const auto stored = (s.data.size() - std::min(s.data.size(), records)) / record;
    const auto key = std::uint32_t{first} << 16 | second;
    std::size_t low = 0, high = std::min<std::size_t>(s.data.u32(header_size), stored);
    while (low < high) {
        const auto middle = low + (high - low) / 2, at = records + middle * record;
        const auto found = s.data.u32(at);
        if (found == key)
            return s.value(at + 4);
        (found < key ? low : high) = found < key ? middle + 1 : middle;
    }
    return 0;
}

// Pairs of glyphs with only marks and joiners between them.
template <class Pair> void kern_pairs(const Subtable &s, Run &run, const Pair &pair) {
    const auto &items = run.glyphs.items;
    std::optional<std::size_t> last;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (items[i].glyph_class == mark_glyph || items[i].ignorable)
            continue;
        run.glyphs.spend();
        if (last && items[*last].mask & run.kerning && items[i].mask & run.kerning) {
            const auto value = pair(items[*last].glyph, items[i].glyph);
            auto &a = run.positions[*last], &b = run.positions[i];
            const auto half = value >> 1, rest = value - half;
            if (s.cross_stream) {
                if (value)
                    (horizontal(run.direction) ? b.y_offset : b.x_offset) = value;
            } else if (horizontal(run.direction)) {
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

void kern_classes(const Subtable &s, Run &run) {
    const Lookup left(s.data.tail(s.data.u32(header_size + 4))), right(s.data.tail(s.data.u32(header_size + 8)));
    const std::size_t values = s.data.u32(header_size + 12);
    kern_pairs(s, run, [&](GlyphId first, GlyphId second) {
        const std::size_t index = std::size_t{left.value(first).value_or(0)} + right.value(second).value_or(0);
        const auto at = values + 2 * index;
        return at + 2 <= s.data.size() ? s.value(at) : 0;
    });
}

// Glyphs are put on a stack, and a list of values is spent on those on top.
void kern_in_context(const Subtable &s, Run &run) {
    constexpr std::uint16_t push = 0x8000, reset = 0x2000;
    constexpr std::int32_t back_to_line = -0x8000;
    const auto body = s.data.tail(header_size);
    const StateMachine machine(body, 2);
    const std::size_t values = body.u32(16);
    std::array<std::size_t, 8> stack{};
    std::size_t depth = 0;
    const auto acts = [&](const Entry &entry) { return body.u16(entry.data) != none; };
    machine.run(run.glyphs, acts, [&](const Entry &entry, std::size_t at) {
        if (entry.flags & reset)
            depth = 0;
        if (entry.flags & push) {
            if (depth < stack.size())
                stack[depth++] = at;
            else
                depth = 0;
        }
        const auto list = body.u16(entry.data);
        if (list == none)
            return;
        auto next = values + 2 * std::size_t{list};
        for (bool last = false; !last && depth;) {
            const auto i = stack[--depth];
            auto value = std::int32_t{body.i16(next)};
            next += 2 * std::max<std::size_t>(1, s.tuples);
            if (i >= run.positions.size())
                continue;
            last = value & 1; // an odd value ends the list
            value &= ~1;
            auto &p = run.positions[i];
            const bool across = horizontal(run.direction);
            if (s.cross_stream) {
                auto &offset = across ? p.y_offset : p.x_offset;
                if (value == back_to_line) {
                    p.attachment = Attachment::none;
                    offset = 0;
                } else if (p.attachment != Attachment::none) {
                    offset += value;
                }
            } else if (run.glyphs.items[i].mask & run.kerning) {
                (across ? p.x_advance : p.y_advance) += value;
                (across ? p.x_offset : p.y_offset) += value;
            }
        }
    });
}

// Marks go where an anchor of theirs meets one of a glyph before.
void attach(const Subtable &s, Bytes anchors, Run &run) {
    constexpr std::uint16_t set_mark = 0x8000;
    enum Action : std::uint32_t { control_points, anchor_points, coordinates };
    struct Point {
        std::int32_t x{}, y{};
    };
    const auto body = s.data.tail(header_size);
    const StateMachine machine(body, 2);
    const auto flags = body.u32(16);
    const auto action = flags >> 30;
    const std::size_t points = flags & 0x00FFFFFF;
    if (action == control_points)
        throw Unsupported("kerx attaches marks by points of outlines");
    if (action == anchor_points && anchors.size() == 0)
        return;
    std::optional<Lookup> lists;
    if (action == anchor_points)
        lists.emplace(anchors.tail(anchors.u32(4)));
    const auto anchor = [&](GlyphId glyph, std::size_t index) -> Point {
        const auto list = lists->value(glyph);
        if (!list)
            return {};
        const auto at = std::size_t{anchors.u32(8)} + *list;
        return index < anchors.u32(at) ? Point{anchors.i16(at + 4 + 4 * index), anchors.i16(at + 6 + 4 * index)} : Point{};
    };
    std::optional<std::size_t> base;
    const auto acts = [&](const Entry &entry) { return body.u16(entry.data) != none; };
    machine.run(run.glyphs, acts, [&](const Entry &entry, std::size_t at) {
        const std::size_t index = body.u16(entry.data);
        if (base && index != none && at < run.positions.size()) {
            Point under, own;
            if (action == anchor_points) {
                const auto pair = points + 4 * index;
                under = anchor(run.glyphs.items[*base].glyph, body.u16(pair));
                own = anchor(run.glyphs.items[at].glyph, body.u16(pair + 2));
            } else if (action == coordinates) {
                const auto four = points + 8 * index;
                under = {body.i16(four), body.i16(four + 2)};
                own = {body.i16(four + 4), body.i16(four + 6)};
            }
            auto &p = run.positions[at];
            p.x_offset = under.x - own.x;
            p.y_offset = under.y - own.y;
            p.attachment = *base == at ? Attachment::none : Attachment::mark;
            p.parent = *base;
        }
        if (entry.flags & set_mark && at < run.positions.size())
            base = at;
    });
}

void turn(Run &run) {
    std::reverse(run.glyphs.items.begin(), run.glyphs.items.end());
    std::reverse(run.positions.begin(), run.positions.end());
    for (auto &p : run.positions)
        if (p.attachment != Attachment::none)
            p.parent = run.positions.size() - 1 - p.parent;
}

// Across the line every glyph follows the one before, until told otherwise.
void chain(Run &run) {
    const auto count = run.positions.size();
    const bool from_end = backward(run.direction);
    for (std::size_t i = 0; i < count; ++i) {
        auto &p = run.positions[i];
        const bool is_first = i == (from_end ? count - 1 : 0);
        p.attachment = is_first ? Attachment::none : Attachment::cursive;
        p.parent = is_first ? 0 : from_end ? i + 1 : i - 1;
    }
}

} // namespace

Kerx::Kerx(std::span<const std::uint8_t> kerx, std::span<const std::uint8_t> ankr) : table_{kerx}, anchors_{ankr} {
    if (!kerx.empty() && table_.u16(0) < 2)
        throw Unsupported("Unsupported kerx table version");
}

void Kerx::apply(GlyphRun &glyphs, Mask feature, Direction direction, std::vector<Position> &positions) const {
    constexpr std::uint32_t vertical = 0x80000000, across = 0x40000000, backwards = 0x10000000;
    if (table_.size() == 0)
        return;
    Run run{glyphs, positions, feature, direction};
    bool chained = false;
    const std::size_t count = table_.u32(4);
    std::size_t at = 8;
    for (std::size_t i = 0; i < count; ++i) {
        const auto length = table_.u32(at);
        // The length of the last subtable is not to be relied on.
        const auto data = i + 1 == count ? table_.tail(at) : table_.slice(at, length);
        if (length < header_size)
            invalid("kerx subtable length");
        at += length;
        const auto coverage = data.u32(4);
        if (horizontal(direction) == static_cast<bool>(coverage & vertical))
            continue;
        const Subtable s{data, static_cast<bool>(coverage & across), data.u32(8)};
        if (s.cross_stream && !chained) {
            chained = true;
            chain(run);
        }
        const bool turned = static_cast<bool>(coverage & backwards) != backward(direction);
        if (turned)
            turn(run);
        const bool from_end = coverage & backwards;
        switch (coverage & 0xFF) {
        case 0:
            if (!from_end)
                kern_pairs(s, run, [&](GlyphId a, GlyphId b) { return listed_pair(s, a, b); });
            break;
        case 1: kern_in_context(s, run); break;
        case 2:
            if (!from_end)
                kern_classes(s, run);
            break;
        case 4: attach(s, anchors_, run); break;
        default: throw Unsupported("Unsupported kerx subtable type");
        }
        if (turned)
            turn(run);
    }
}

} // namespace glyphometry::layout
