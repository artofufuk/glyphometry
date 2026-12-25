#include "positioning.hpp"

#include <algorithm>
#include <utility>

namespace glyphometry::layout {

using sfnt::invalid;
using Attachment = Position::Attachment;

Positioning::Positioning(GlyphRun &run, const LayoutTable &gpos, Direction direction,
                         const sfnt::StoreInstance *deltas, std::vector<Position> &positions)
    : LookupEngine(run, gpos), direction_(direction), deltas_(deltas), positions_(positions) {}

bool Positioning::apply_subtable(const LookupUse &use, std::size_t st, std::size_t i, int depth) {
    switch (use.lookup->type) {
    case 1:
        return single(st, i);
    case 2:
        return pair(use, st, i);
    case 3:
        return cursive(use, st, i);
    case 4: // mark to base
    case 5: // mark to ligature
    case 6: // mark to mark
        return mark(use, st, i);
    case 7:
        return apply_context(use, st, i, depth, false);
    case 8:
        return apply_context(use, st, i, depth, true);
    default:
        return false;
    }
}

void Positioning::adjust(std::size_t i, const Value &value) {
    auto &p = positions_[i];
    p.x_offset += value.x_placement;
    p.y_offset += value.y_placement;
    if (horizontal(direction_))
        p.x_advance += value.x_advance;
    else
        p.y_advance -= value.y_advance; // stored values grow downwards
}

bool Positioning::single(std::size_t st, std::size_t i) {
    const auto format = b_.u16(st);
    const auto index = covered(st, run_.items[i].glyph);
    if (!index)
        return false;
    const auto value_format = b_.u16(st + 4);
    if (format == 1) {
        adjust(i, read_value(b_, st, st + 6, value_format, deltas_));
    } else if (format == 2) {
        if (*index >= b_.u16(st + 6))
            invalid("SinglePos coverage beyond its values");
        adjust(i, read_value(b_, st, st + 8 + *index * value_size(value_format), value_format, deltas_));
    } else {
        invalid("unknown SinglePos format");
    }
    next_ = i + 1;
    return true;
}

// Accepts whatever glyph the lookup sees next.
constexpr auto any_glyph = [](const Item &) { return Match::maybe; };

Value Positioning::value(const PairValues &pair, bool second) const {
    return second ? read_value(b_, pair.parent, pair.second, pair.second_format, deltas_)
                  : read_value(b_, pair.parent, pair.first, pair.first_format, deltas_);
}

bool Positioning::pair(const LookupUse &use, std::size_t st, std::size_t i) {
    const auto second = run_.next(use, i, true, 0, any_glyph);
    if (!second)
        return false;
    const auto values = pair_values(b_, st, run_.items[i].glyph, run_.items[*second].glyph);
    if (!values)
        return false;
    adjust(i, value(*values, false));
    adjust(*second, value(*values, true));
    // The second glyph can start the next pair unless this one changed it.
    next_ = values->second_format ? *second + 1 : *second;
    return true;
}

bool Positioning::cursive(const LookupUse &use, std::size_t st, std::size_t i) {
    if (b_.u16(st) != 1)
        invalid("unknown CursivePos format");
    // Every covered glyph has an entry and an exit anchor, either may be missing.
    const std::size_t count = b_.u16(st + 4);
    const auto record = [&](std::size_t index) { return st + 6 + index * 4; };
    const auto here = covered(st, run_.items[i].glyph);
    if (!here)
        return false;
    if (*here >= count)
        invalid("CursivePos coverage beyond its records");
    b_.require(record(0), count * 4);
    if (!b_.u16(record(*here)))
        return false;
    const auto j = run_.previous(use, i, true, 0, any_glyph);
    if (!j)
        return false;
    const auto there = covered(st, run_.items[*j].glyph);
    if (!there || *there >= count || !b_.u16(record(*there) + 2))
        return false;
    const auto entry = read_anchor(b_, follow(b_, st, record(*here), "entry Anchor"), deltas_);
    const auto exit = read_anchor(b_, follow(b_, st, record(*there) + 2, "exit Anchor"), deltas_);

    // Along the line the glyphs come so close that the anchors meet: one ends
    // at its anchor and the other starts there.
    auto &previous = positions_[*j], &current = positions_[i];
    const auto end_at = [](std::int32_t &advance, std::int32_t offset, std::int32_t anchor) {
        advance = anchor + offset;
    };
    const auto start_at = [](std::int32_t &advance, std::int32_t &offset, std::int32_t anchor) {
        const auto shift = anchor + offset;
        advance -= shift;
        offset -= shift;
    };
    switch (direction_) {
    case Direction::right_to_left:
        start_at(previous.x_advance, previous.x_offset, exit.x);
        end_at(current.x_advance, current.x_offset, entry.x);
        break;
    case Direction::top_to_bottom:
        end_at(previous.y_advance, previous.y_offset, exit.y);
        start_at(current.y_advance, current.y_offset, entry.y);
        break;
    case Direction::bottom_to_top:
        start_at(previous.y_advance, previous.y_offset, exit.y);
        end_at(current.y_advance, 0, entry.y);
        break;
    default:
        end_at(previous.x_advance, previous.x_offset, exit.x);
        start_at(current.x_advance, current.x_offset, entry.x);
    }

    // Across the line one glyph follows the other: the later one the earlier,
    // unless the flag keeps the last glyph on the baseline.
    const auto rise = horizontal(direction_) ? exit.y - entry.y : exit.x - entry.x;
    if (use.flag & right_to_left)
        attach_cursively(*j, i, -rise);
    else
        attach_cursively(i, *j, rise);
    next_ = i + 1;
    return true;
}

std::int32_t &Positioning::cross_offset(std::size_t i) const {
    return horizontal(direction_) ? positions_[i].y_offset : positions_[i].x_offset;
}

void Positioning::attach_cursively(std::size_t child, std::size_t parent, std::int32_t offset) {
    // The chain that the child hung on now hangs on the child.
    turn_chain(child, parent);
    positions_[child].attachment = Attachment::cursive;
    positions_[child].parent = parent;
    cross_offset(child) = offset;
    // Two glyphs cannot hang on each other.
    if (positions_[parent].attachment != Attachment::none && positions_[parent].parent == child) {
        positions_[parent].attachment = Attachment::none;
        cross_offset(parent) = 0;
    }
}

// Turns the links of a chain around, from i up to its root or to the glyph
// that i is about to hang on.
void Positioning::turn_chain(std::size_t i, std::size_t new_parent) {
    std::vector<std::size_t> chain;
    while (positions_[i].attachment == Attachment::cursive) {
        const auto parent = positions_[i].parent;
        positions_[i].attachment = Attachment::none;
        if (parent == new_parent)
            break;
        chain.push_back(i);
        i = parent;
    }
    for (; !chain.empty(); chain.pop_back()) {
        const auto child = chain.back();
        positions_[i].attachment = Attachment::cursive;
        positions_[i].parent = child;
        cross_offset(i) = -cross_offset(child);
        i = child;
    }
}

// Marks attach to the previous glyph that is not a mark, whatever glyphs the
// lookup flags skip.
std::optional<std::size_t> Positioning::glyph_under_mark(const LookupUse &use, std::size_t bases,
                                                         std::size_t mark) const {
    auto no_marks = use;
    no_marks.flag = ignore_marks;
    // Of the glyphs that one glyph was split into only the first counts,
    // unless a mark is among them.
    const auto &items = run_.items;
    const auto split_off = [&](std::size_t i) {
        return items[i].multiplied && items[i].component && i > 0 && items[i - 1].glyph_class != mark_glyph &&
               items[i - 1].multiplied && items[i].ligature == items[i - 1].ligature &&
               items[i].component == items[i - 1].component + 1;
    };
    while (const auto found = run_.previous(no_marks, mark, true, 0, any_glyph)) {
        if (use.lookup->type == 5 || !split_off(*found) || coverage_index(b_, bases, items[*found].glyph))
            return found;
        mark = *found;
    }
    return std::nullopt;
}

std::optional<std::size_t> Positioning::mark_under_mark(const LookupUse &use, std::size_t mark) const {
    // Only the mark filters of the flag apply here: a base glyph stops the
    // search even when the lookup ignores base glyphs.
    auto marks_only = use;
    marks_only.flag &= static_cast<std::uint16_t>(~(ignore_bases | ignore_ligatures | ignore_marks));
    const auto under = run_.previous(marks_only, mark, true, 0, any_glyph);
    if (!under || run_.items[*under].glyph_class != mark_glyph)
        return std::nullopt;
    // Both marks must sit on the same base or ligature component. A mark that
    // became a ligature itself has an id and no component.
    const auto &a = run_.items[mark], &b = run_.items[*under];
    const auto is_ligature = [](const Item &m) { return m.ligature && !m.component; };
    const bool together = a.ligature == b.ligature ? a.ligature == 0 || a.component == b.component
                                                   : is_ligature(a) || is_ligature(b);
    return together ? under : std::nullopt;
}

std::optional<Anchor> Positioning::base_anchor(std::size_t base_array, std::size_t index, std::size_t classes,
                                               std::size_t mark_class) const {
    const std::size_t count = b_.u16(base_array);
    if (index >= count)
        invalid("base coverage beyond its records");
    b_.require(base_array + 2, count * classes * 2);
    const auto field = base_array + 2 + (index * classes + mark_class) * 2;
    if (!b_.u16(field))
        return std::nullopt;
    return read_anchor(b_, follow(b_, base_array, field, "base Anchor"), deltas_);
}

std::optional<Anchor> Positioning::ligature_anchor(std::size_t ligature_array, std::size_t index, std::size_t classes,
                                                   std::size_t mark_class, const Item &mark,
                                                   const Item &ligature) const {
    if (index >= b_.u16(ligature_array))
        invalid("ligature coverage beyond its records");
    const auto attach = follow(b_, ligature_array, ligature_array + 2 + index * 2, "LigatureAttach");
    const std::size_t components = b_.u16(attach);
    if (components == 0)
        return std::nullopt;
    // A mark that followed another ligature, or none, goes on the last component.
    std::size_t component = components;
    if (mark.ligature && mark.ligature == ligature.ligature && mark.component > 0)
        component = std::min<std::size_t>(mark.component, components);
    b_.require(attach + 2, components * classes * 2);
    const auto field = attach + 2 + ((component - 1) * classes + mark_class) * 2;
    if (!b_.u16(field))
        return std::nullopt;
    return read_anchor(b_, follow(b_, attach, field, "ligature Anchor"), deltas_);
}

bool Positioning::mark(const LookupUse &use, std::size_t st, std::size_t i) {
    if (b_.u16(st) != 1)
        invalid("unknown mark attachment format");
    const auto mark_index = covered(st, run_.items[i].glyph);
    if (!mark_index)
        return false;
    const std::size_t classes = b_.u16(st + 6);
    const auto mark_array = follow(b_, st, st + 8, "MarkArray");
    const auto bases = follow(b_, st, st + 4, "base Coverage");
    const auto under = use.lookup->type == 6 ? mark_under_mark(use, i) : glyph_under_mark(use, bases, i);
    if (!under)
        return false;
    const auto base_index = coverage_index(b_, bases, run_.items[*under].glyph);
    if (!base_index)
        return false;

    if (*mark_index >= b_.u16(mark_array))
        invalid("mark coverage beyond its records");
    const auto record = mark_array + 2 + *mark_index * 4;
    const std::size_t mark_class = b_.u16(record);
    if (mark_class >= classes)
        invalid("mark class out of range");
    const auto own = read_anchor(b_, follow(b_, mark_array, record + 2, "mark Anchor"), deltas_);
    const auto base_array = follow(b_, st, st + 10, "base array");
    const auto base = use.lookup->type == 5
                          ? ligature_anchor(base_array, *base_index, classes, mark_class, run_.items[i],
                                            run_.items[*under])
                          : base_anchor(base_array, *base_index, classes, mark_class);
    if (!base)
        return false;

    auto &p = positions_[i];
    p.x_offset = base->x - own.x;
    p.y_offset = base->y - own.y;
    p.attachment = Attachment::mark;
    p.parent = *under;
    next_ = i + 1;
    return true;
}

namespace {

void add_parent_offset(std::vector<Position> &positions, std::size_t i, Direction direction) {
    auto &p = positions[i];
    const auto &parent = positions[p.parent];
    if (p.attachment == Attachment::cursive) {
        if (horizontal(direction))
            p.y_offset += parent.y_offset;
        else
            p.x_offset += parent.x_offset;
        return;
    }
    // Mark offsets start at the origin of their base, not at their own. In a
    // backward run, which is still to be reversed, the glyphs that come
    // between are the mark itself and those behind the base.
    p.x_offset += parent.x_offset;
    p.y_offset += parent.y_offset;
    const bool reversed = backward(direction);
    const int sign = reversed ? 1 : -1;
    for (auto k = p.parent + (reversed ? 1 : 0); k < i + (reversed ? 1 : 0); ++k) {
        p.x_offset += sign * positions[k].x_advance;
        p.y_offset += sign * positions[k].y_advance;
    }
}

} // namespace

void place_attachments(std::vector<Position> &positions, Direction direction) {
    std::vector<bool> placed(positions.size(), false);
    std::vector<std::size_t> chain;
    for (std::size_t i = 0; i < positions.size(); ++i) {
        // Parents come first. A cycle ends at the glyph where it began.
        for (auto k = i; !placed[k] && positions[k].attachment != Attachment::none; k = positions[k].parent) {
            placed[k] = true;
            chain.push_back(k);
        }
        for (; !chain.empty(); chain.pop_back())
            add_parent_offset(positions, chain.back(), direction);
    }
}

} // namespace glyphometry::layout
