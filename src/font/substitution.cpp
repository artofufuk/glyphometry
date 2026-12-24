#include "substitution.hpp"

#include <algorithm>

namespace glyphometry::layout {

using sfnt::invalid;

namespace {
constexpr std::uint16_t reverse_chained_type = 8;
}

Substitution::Substitution(GlyphRun &run, const LayoutTable &gsub, std::uint16_t alternate)
    : LookupEngine(run, gsub), alternate_(alternate) {}

void Substitution::apply_lookup(std::size_t index) {
    const auto &lookup = table_.lookups().at(index);
    if (lookup.type == reverse_chained_type) {
        for (std::size_t i = run_.size(); i-- > 0;) {
            run_.spend();
            if (!run_.skipped(lookup, run_.items[i]))
                apply(lookup, i);
        }
        return;
    }
    for (std::size_t i = 0; i < run_.size();) {
        run_.spend();
        i = !run_.skipped(lookup, run_.items[i]) && apply(lookup, i) ? next_ : i + 1;
    }
}

bool Substitution::apply_subtable(const LayoutTable::Lookup &lookup, std::size_t st, std::size_t i, int depth) {
    switch (lookup.type) {
    case 1:
        return single(st, i);
    case 2:
        return one_to_many(st, i, false);
    case 3:
        return one_to_many(st, i, true);
    case 4:
        return ligature(lookup, st, i);
    case 5:
        return apply_context(lookup, st, i, depth, false);
    case 6:
        return apply_context(lookup, st, i, depth, true);
    case reverse_chained_type:
        return reverse_chained(lookup, st, i);
    default:
        return false;
    }
}

void Substitution::substitute(std::size_t i, GlyphId glyph) {
    run_.set_glyph(run_.items[i], glyph);
    next_ = i + 1;
}

bool Substitution::single(std::size_t st, std::size_t i) {
    const auto format = b_.u16(st);
    const auto glyph = run_.items[i].glyph;
    const auto index = covered(st, glyph);
    if (!index)
        return false;
    if (format == 1) {
        substitute(i, static_cast<GlyphId>((glyph + b_.u16(st + 4)) & 0xFFFF));
    } else if (format == 2) {
        if (*index >= b_.u16(st + 4))
            invalid("SingleSubst coverage beyond its substitutes");
        substitute(i, b_.u16(st + 6 + *index * 2));
    } else {
        invalid("unknown SingleSubst format");
    }
    return true;
}

// Multiple substitutions write the whole sequence, alternate ones one of it.
bool Substitution::one_to_many(std::size_t st, std::size_t i, bool choose_one) {
    if (b_.u16(st) != 1)
        invalid("unknown Multiple or Alternate substitution format");
    const auto index = covered(st, run_.items[i].glyph);
    if (!index)
        return false;
    if (*index >= b_.u16(st + 4))
        invalid("substitution coverage beyond its sequences");
    const auto sequence = read_sequence(follow(b_, st, st + 6 + *index * 2, "Sequence"));
    if (choose_one) {
        if (sequence.count == 0)
            return false;
        substitute(i, b_.u16(sequence.at + std::min<std::size_t>(alternate_, sequence.count - 1) * 2));
        return true;
    }
    std::vector<GlyphId> glyphs;
    glyphs.reserve(sequence.count);
    for (std::size_t k = 0; k < sequence.count; ++k)
        glyphs.push_back(b_.u16(sequence.at + k * 2));
    run_.replace(i, glyphs);
    next_ = i + glyphs.size();
    return true;
}

bool Substitution::ligature(const LayoutTable::Lookup &lookup, std::size_t st, std::size_t i) {
    if (b_.u16(st) != 1)
        invalid("unknown LigatureSubst format");
    const auto index = covered(st, run_.items[i].glyph);
    if (!index)
        return false;
    if (*index >= b_.u16(st + 4))
        invalid("LigatureSubst coverage beyond its sets");
    const auto set = follow(b_, st, st + 6 + *index * 2, "LigatureSet");
    const auto ligatures = read_sequence(set);
    for (std::size_t k = 0; k < ligatures.count; ++k) {
        run_.spend();
        const auto at = follow(b_, set, ligatures.at + k * 2, "Ligature");
        const std::size_t components = b_.u16(at + 2);
        if (components == 0)
            invalid("Ligature without components");
        const Sequence rest{at + 4, components - 1};
        b_.require(rest.at, rest.count * 2);
        std::vector<std::size_t> matched{i};
        if (match_after(lookup, i, rest, {GlyphTest::Kind::glyph}, &matched)) {
            join(matched, b_.u16(at));
            return true;
        }
    }
    return false;
}

void Substitution::join(const std::vector<std::size_t> &matched, GlyphId glyph) {
    auto &items = run_.items;
    auto &first = items[matched.front()];
    const auto &last = items[matched.back()];
    const unsigned id = ++last_ligature_;
    std::size_t cluster = first.cluster;
    unsigned components = 0;
    for (const auto m : matched) {
        cluster = std::min(cluster, items[m].cluster);
        components += items[m].components;
    }

    // Marks between the components keep their place and remember which
    // component they followed, for mark-to-ligature attachment.
    unsigned component = first.components;
    for (std::size_t m = 1; m < matched.size(); ++m) {
        for (std::size_t k = matched[m - 1] + 1; k < matched[m]; ++k)
            if (items[k].glyph_class == mark_glyph) {
                items[k].ligature = id;
                items[k].component = component;
            }
        component += items[matched[m]].components;
    }
    // So do the marks that already followed a component of the last glyph.
    for (std::size_t k = matched.back() + 1; k < items.size() && items[k].glyph_class == mark_glyph; ++k)
        if (items[k].component == 0) {
            break;
        } else if (items[k].ligature == last.ligature) {
            items[k].ligature = id;
            items[k].component += component - last.components;
        }

    run_.set_glyph(first, glyph);
    first.cluster = cluster;
    first.ligature = id;
    first.component = 0;
    first.components = std::max(components, 1u);
    for (std::size_t m = matched.size(); m-- > 1;)
        items.erase(items.begin() + static_cast<std::ptrdiff_t>(matched[m]));
    // Clusters of marks that sat inside the ligature merge with it.
    for (std::size_t k = matched.front() + 1; k < items.size() && items[k].ligature == id; ++k)
        items[k].cluster = cluster;
    next_ = matched.front() + 1;
}

bool Substitution::reverse_chained(const LayoutTable::Lookup &lookup, std::size_t st, std::size_t i) {
    if (b_.u16(st) != 1)
        invalid("unknown ReverseChainSingleSubst format");
    const auto index = covered(st, run_.items[i].glyph);
    if (!index)
        return false;
    const GlyphTest listed{GlyphTest::Kind::coverage, st};
    const auto before = read_sequence(st + 4);
    if (!match_before(lookup, i, before, listed))
        return false;
    const auto after = read_sequence(before.end());
    if (!match_after(lookup, i, after, listed))
        return false;
    if (*index >= b_.u16(after.end()))
        invalid("ReverseChainSingleSubst coverage beyond its substitutes");
    substitute(i, b_.u16(after.end() + 2 + *index * 2));
    return true;
}

} // namespace glyphometry::layout
