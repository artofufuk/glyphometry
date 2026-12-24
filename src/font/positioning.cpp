#include "positioning.hpp"

#include <algorithm>
#include <utility>

namespace glyphometry::layout {

using sfnt::invalid;
using Attachment = Position::Attachment;

Positioning::Positioning(GlyphRun &run, const LayoutTable &gpos, std::vector<Position> &positions)
    : LookupEngine(run, gpos), positions_(positions) {}

void Positioning::apply_lookup(std::size_t index) {
    const auto &lookup = table_.lookups().at(index);
    for (std::size_t i = 0; i < run_.size();) {
        run_.spend();
        const bool applied = !run_.skipped(lookup, run_.items[i]) && apply(lookup, i);
        i = applied ? std::max(next_, i + 1) : i + 1;
    }
}

bool Positioning::apply_subtable(const LayoutTable::Lookup &lookup, std::size_t st, std::size_t i, int depth) {
    switch (lookup.type) {
    case 1:
        return single(st, i);
    case 2:
        return pair(lookup, st, i);
    case 3:
        return cursive(lookup, st, i);
    case 4: // mark to base
    case 5: // mark to ligature
    case 6: // mark to mark
        return mark(lookup, st, i);
    case 7:
        return apply_context(lookup, st, i, depth, false);
    case 8:
        return apply_context(lookup, st, i, depth, true);
    default:
        return false;
    }
}

void Positioning::adjust(std::size_t i, const Value &value) {
    auto &p = positions_[i];
    p.x_offset += value.x_placement;
    p.y_offset += value.y_placement;
    p.x_advance += value.x_advance;
    p.y_advance += value.y_advance;
}

bool Positioning::single(std::size_t st, std::size_t i) {
    const auto format = b_.u16(st);
    const auto index = covered(st, run_.items[i].glyph);
    if (!index)
        return false;
    const auto value_format = b_.u16(st + 4);
    if (format == 1) {
        adjust(i, read_value(b_, st + 6, value_format));
    } else if (format == 2) {
        if (*index >= b_.u16(st + 6))
            invalid("SinglePos coverage beyond its values");
        adjust(i, read_value(b_, st + 8 + *index * value_size(value_format), value_format));
    } else {
        invalid("unknown SinglePos format");
    }
    next_ = i + 1;
    return true;
}

bool Positioning::pair(const LayoutTable::Lookup &lookup, std::size_t st, std::size_t i) {
    const auto second = run_.next(lookup, i);
    if (!second)
        return false;
    const auto values = pair_values(b_, st, run_.items[i].glyph, run_.items[*second].glyph);
    if (!values)
        return false;
    adjust(i, read_value(b_, values->first, values->first_format));
    adjust(*second, read_value(b_, values->second, values->second_format));
    // The second glyph can start the next pair unless this one changed it.
    next_ = values->second_format ? *second + 1 : *second;
    return true;
}

bool Positioning::cursive(const LayoutTable::Lookup &lookup, std::size_t st, std::size_t i) {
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
    const auto j = run_.previous(lookup, i);
    if (!j)
        return false;
    const auto there = covered(st, run_.items[*j].glyph);
    if (!there || *there >= count || !b_.u16(record(*there) + 2))
        return false;
    const auto entry = read_anchor(b_, follow(b_, st, record(*here), "entry Anchor"));
    const auto exit = read_anchor(b_, follow(b_, st, record(*there) + 2, "exit Anchor"));

    auto &previous = positions_[*j];
    auto &current = positions_[i];
    previous.x_advance = exit.x + previous.x_offset;
    const auto shift = entry.x + current.x_offset;
    current.x_advance -= shift;
    current.x_offset -= shift;

    std::size_t child = *j, parent = i;
    auto rise = entry.y - exit.y;
    if (lookup.flag & right_to_left) {
        std::swap(child, parent);
        rise = -rise;
    }
    // Break a chain that already runs the other way.
    if (positions_[parent].attachment == Attachment::cursive && positions_[parent].parent == child) {
        positions_[parent].attachment = Attachment::none;
        positions_[parent].y_offset = 0;
    }
    positions_[child].attachment = Attachment::cursive;
    positions_[child].parent = parent;
    positions_[child].y_offset = rise;
    next_ = i + 1;
    return true;
}

// Marks attach to the previous glyph that is not a mark, whatever glyphs the
// lookup flags skip.
std::optional<std::size_t> Positioning::glyph_under_mark(std::size_t mark) const {
    while (mark-- > 0)
        if (run_.items[mark].glyph_class != mark_glyph)
            return mark;
    return std::nullopt;
}

std::optional<std::size_t> Positioning::mark_under_mark(const LayoutTable::Lookup &lookup, std::size_t mark) const {
    // Only the mark filters of the flag apply here: a base glyph stops the
    // search even when the lookup ignores base glyphs.
    auto marks_only = lookup;
    marks_only.flag &= static_cast<std::uint16_t>(~(ignore_bases | ignore_ligatures | ignore_marks));
    const auto under = run_.previous(marks_only, mark);
    if (!under || run_.items[*under].glyph_class != mark_glyph)
        return std::nullopt;
    // Both marks must sit on the same base or ligature component. A mark that
    // became a ligature itself has an id and no component.
    const auto &a = run_.items[mark], &b = run_.items[*under];
    const bool together = a.ligature == b.ligature ? a.ligature == 0 || a.component == b.component
                                                   : (a.ligature > 0 && !a.component) || (b.ligature > 0 && !b.component);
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
    return read_anchor(b_, follow(b_, base_array, field, "base Anchor"));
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
    return read_anchor(b_, follow(b_, attach, field, "ligature Anchor"));
}

bool Positioning::mark(const LayoutTable::Lookup &lookup, std::size_t st, std::size_t i) {
    if (b_.u16(st) != 1)
        invalid("unknown mark attachment format");
    const auto mark_index = covered(st, run_.items[i].glyph);
    if (!mark_index)
        return false;
    const std::size_t classes = b_.u16(st + 6);
    const auto mark_array = follow(b_, st, st + 8, "MarkArray");
    const auto under = lookup.type == 6 ? mark_under_mark(lookup, i) : glyph_under_mark(i);
    if (!under)
        return false;
    const auto base_index = coverage_index(b_, follow(b_, st, st + 4, "base Coverage"), run_.items[*under].glyph);
    if (!base_index)
        return false;

    if (*mark_index >= b_.u16(mark_array))
        invalid("mark coverage beyond its records");
    const auto record = mark_array + 2 + *mark_index * 4;
    const std::size_t mark_class = b_.u16(record);
    if (mark_class >= classes)
        invalid("mark class out of range");
    const auto own = read_anchor(b_, follow(b_, mark_array, record + 2, "mark Anchor"));
    const auto base_array = follow(b_, st, st + 10, "base array");
    const auto base = lookup.type == 5 ? ligature_anchor(base_array, *base_index, classes, mark_class, run_.items[i],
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

void add_parent_offset(std::vector<Position> &positions, std::size_t i) {
    auto &p = positions[i];
    const auto &parent = positions[p.parent];
    p.y_offset += parent.y_offset;
    if (p.attachment == Attachment::cursive)
        return;
    // Mark offsets start at the origin of their base, not at their own.
    p.x_offset += parent.x_offset;
    for (std::size_t k = p.parent; k < i; ++k) {
        p.x_offset -= positions[k].x_advance;
        p.y_offset -= positions[k].y_advance;
    }
}

} // namespace

void place_attachments(std::vector<Position> &positions) {
    std::vector<bool> placed(positions.size(), false);
    std::vector<std::size_t> chain;
    for (std::size_t i = 0; i < positions.size(); ++i) {
        // Parents come first. A cycle ends at the glyph where it began.
        for (auto k = i; !placed[k] && positions[k].attachment != Attachment::none; k = positions[k].parent) {
            placed[k] = true;
            chain.push_back(k);
        }
        for (; !chain.empty(); chain.pop_back())
            add_parent_offset(positions, chain.back());
    }
}

} // namespace glyphometry::layout
