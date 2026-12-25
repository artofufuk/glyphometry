#include "substitution.hpp"

#include <algorithm>
#include <bit>

namespace glyphometry::layout {

using sfnt::invalid;

namespace {
constexpr std::uint16_t reverse_chained_type = 8;
}

void Substitution::apply_lookup(const LookupUse &use) {
    if (use.lookup->type != reverse_chained_type) {
        apply_to_all(use);
        return;
    }
    for (std::size_t i = run_.size(); i-- > 0;) {
        run_.spend();
        if (starts_at(use, run_.items[i]))
            apply(use, i);
    }
}

bool Substitution::takes(const Gdef &gdef, const LayoutTable &gsub, std::size_t lookup,
                         std::span<const GlyphId> glyphs, bool without_context) {
    std::vector<Item> items(glyphs.size());
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        items[i].glyph = glyphs[i]; // without a class, so that no flag skips it
        items[i].mask = ~Mask{0};
    }
    GlyphRun run(gdef, {});
    run.items = std::move(items);
    Substitution substitution(run, gsub);
    substitution.trial_ = without_context ? Trial::no_context : Trial::any_context;
    return substitution.apply(LookupUse(gsub, lookup), 0);
}

bool Substitution::apply_subtable(const LookupUse &use, std::size_t st, std::size_t i, int depth) {
    if (trial_ != Trial::off && (use.lookup->type <= 3 || use.lookup->type == reverse_chained_type))
        return run_.size() == 1 && covered(st, run_.items[i].glyph);
    switch (use.lookup->type) {
    case 1:
        return single(st, i);
    case 2:
        return one_to_many(use, st, i, false);
    case 3:
        return one_to_many(use, st, i, true);
    case 4:
        return ligature(use, st, i);
    case 5:
        return apply_context(use, st, i, depth, false);
    case 6:
        return apply_context(use, st, i, depth, true);
    case reverse_chained_type:
        return reverse_chained(use, st, i, depth);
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

// The alternate that the value of the feature asks for, from 1. More than
// `count` when there is none.
std::size_t Substitution::alternate(const LookupUse &use, const Item &item, std::size_t count) {
    if (use.random) {
        random_ = random_ * 48271 % 2147483647; // the minimal standard generator
        return random_ % count + 1;
    }
    return static_cast<std::size_t>((item.mask & use.mask) >> std::countr_zero(use.mask));
}

// Multiple substitutions write the whole sequence, alternate ones one of it.
bool Substitution::one_to_many(const LookupUse &use, std::size_t st, std::size_t i, bool choose_one) {
    if (b_.u16(st) != 1)
        invalid("unknown Multiple or Alternate substitution format");
    const auto index = covered(st, run_.items[i].glyph);
    if (!index)
        return false;
    if (*index >= b_.u16(st + 4))
        invalid("substitution coverage beyond its sequences");
    const auto sequence = read_sequence(follow(b_, st, st + 6 + *index * 2, "Sequence"));
    if (choose_one) {
        const auto chosen = sequence.count ? alternate(use, run_.items[i], sequence.count) : 0;
        if (chosen == 0 || chosen > sequence.count)
            return false;
        substitute(i, b_.u16(sequence.at + (chosen - 1) * 2));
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

bool Substitution::ligature(const LookupUse &use, std::size_t st, std::size_t i) {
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
        if (match_input(use, rest, {GlyphTest::Kind::glyph}, matched)) {
            if (trial_ != Trial::off) {
                if (matched.size() == run_.size())
                    return true;
                continue;
            }
            if (matched.size() == 1)
                substitute(i, b_.u16(at));
            else
                join(matched, b_.u16(at));
            return true;
        }
    }
    return false;
}

void Substitution::join(const std::vector<std::size_t> &matched, GlyphId glyph) {
    auto &items = run_.items;
    const auto front = matched.front(), back = matched.back();
    const auto is_mark = [&](std::size_t i) { return items[i].glyph_class == mark_glyph; };
    const bool marks_follow = std::all_of(matched.begin() + 1, matched.end(), is_mark);
    // A base that takes its marks in is still a base, and marks that join are
    // still a mark. Both keep their place, and only other ligatures get
    // components of their own.
    const bool all_marks = marks_follow && is_mark(front);
    const bool makes_ligature = !marks_follow || (!all_marks && items[front].glyph_class != base_glyph);
    const unsigned id = makes_ligature ? ++last_ligature_ : 0;

    merge_clusters(items, front, back + 1);

    // Marks between the components remember which component they followed, for
    // mark-to-ligature attachment, and so do marks behind the last one that
    // already hung on it. A mark on a former ligature keeps its place there.
    const auto count_of = [&](std::size_t i) {
        return items[i].glyph_class == ligature_glyph ? items[i].components : 1;
    };
    unsigned before = 0, last = count_of(front);
    auto last_id = items[front].ligature;
    const auto hang = [&](Item &mark) {
        const auto component = mark.component ? std::min(mark.component, last) : last;
        mark.ligature = id;
        mark.component = before + component;
    };
    for (std::size_t m = 1; m < matched.size(); ++m) {
        if (makes_ligature)
            for (auto k = matched[m - 1] + 1; k < matched[m]; ++k)
                hang(items[k]);
        before += last;
        last = count_of(matched[m]);
        last_id = items[matched[m]].ligature;
    }
    if (!all_marks && last_id)
        for (auto k = back + 1; k < items.size() && items[k].ligature == last_id && items[k].component; ++k)
            hang(items[k]);

    auto &first = items[front];
    if (makes_ligature) {
        first.ligature = id;
        first.component = 0;
        first.components = before + last;
        if (first.category == unicode::Category::nonspacing_mark)
            first.category = unicode::Category::other_letter;
    }
    run_.set_glyph(first, glyph, makes_ligature ? ligature_glyph : 0);
    first.ligated = true;
    first.multiplied = false;
    for (std::size_t m = matched.size(); m-- > 1;)
        items.erase(iterator_at(items, matched[m]));
    next_ = back + 2 - matched.size();
}

bool Substitution::reverse_chained(const LookupUse &use, std::size_t st, std::size_t i, int depth) {
    if (depth)
        return false; // not for contextual lookups
    if (b_.u16(st) != 1)
        invalid("unknown ReverseChainSingleSubst format");
    const auto index = covered(st, run_.items[i].glyph);
    if (!index)
        return false;
    const GlyphTest listed{GlyphTest::Kind::coverage, st};
    const auto before = read_sequence(st + 4);
    if (!match_before(use, i, before, listed))
        return false;
    const auto after = read_sequence(before.end());
    if (!match_after(use, i, i, after, listed))
        return false;
    if (*index >= b_.u16(after.end()))
        invalid("ReverseChainSingleSubst coverage beyond its substitutes");
    substitute(i, b_.u16(after.end() + 2 + *index * 2));
    return true;
}

} // namespace glyphometry::layout
