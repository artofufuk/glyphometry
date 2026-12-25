#include "lookup_engine.hpp"

#include <algorithm>
#include <numeric>
#include <utility>

namespace glyphometry::layout {

using sfnt::invalid;

namespace {
constexpr int max_nesting = 64;
}

LookupEngine::LookupEngine(GlyphRun &run, const LayoutTable &table) : run_(run), table_(table), b_{table.bytes()} {}

bool LookupEngine::apply(const LookupUse &use, std::size_t i, int depth) {
    if (depth > max_nesting)
        return false;
    for (const auto subtable : use.lookup->subtables) {
        run_.spend();
        if (apply_subtable(use, subtable, i, depth))
            return true;
    }
    return false;
}

void LookupEngine::apply_to_all(const LookupUse &use) {
    for (std::size_t i = 0; i < run_.size();) {
        run_.spend();
        i = starts_at(use, run_.items[i]) && apply(use, i) ? next_ : i + 1;
    }
}

std::optional<std::size_t> LookupEngine::covered(std::size_t subtable, GlyphId glyph) const {
    return coverage_index(b_, follow(b_, subtable, subtable + 2, "Coverage"), glyph);
}

LookupEngine::Sequence LookupEngine::read_sequence(std::size_t at) const {
    const Sequence out{at + 2, b_.u16(at)};
    b_.require(out.at, out.count * 2);
    return out;
}

bool LookupEngine::matches(GlyphTest test, std::size_t value, GlyphId glyph) const {
    switch (test.kind) {
    case GlyphTest::Kind::glyph:
        return value == glyph;
    case GlyphTest::Kind::glyph_class:
        return value == (test.table ? class_of(b_, test.table, glyph) : 0);
    case GlyphTest::Kind::coverage:
        return coverage_index(b_, test.table + value, glyph).has_value();
    }
    return false;
}

// Whether the ligature that the mark before i hangs on is one that the lookup
// passes over.
bool LookupEngine::ligature_below_skipped(const LookupUse &use, std::size_t i) const {
    const auto id = run_.items[i].ligature;
    while (i-- > 0 && run_.items[i].ligature == id)
        if (run_.items[i].component == 0)
            return run_.skipped(use, run_.items[i]);
    return false;
}

bool LookupEngine::match_input(const LookupUse &use, Sequence sequence, GlyphTest test,
                               std::vector<std::size_t> &matched) const {
    constexpr std::size_t max_input = 64;
    if (sequence.count >= max_input)
        return false;
    auto i = matched.front();
    const auto &first = run_.items[i];
    const auto syllable = syllable_of(use, i);
    for (std::size_t k = 0; k < sequence.count; ++k) {
        const auto value = b_.u16(sequence.at + k * 2);
        const auto next = run_.next(use, i, true, syllable, [&](const Item &item) {
            return matches(test, value, item.glyph) ? Match::yes : Match::no;
        });
        if (!next)
            return false;
        i = *next;
        matched.push_back(i);
        // Marks join only if they hang on the same component, or if what they
        // hang on is out of the lookup's sight.
        const auto &item = run_.items[i];
        const bool same = first.ligature == item.ligature && first.component == item.component;
        if (first.ligature && first.component ? !same && !ligature_below_skipped(use, matched.front())
                                              : item.ligature && item.component && item.ligature != first.ligature)
            return false;
    }
    return true;
}

bool LookupEngine::match_after(const LookupUse &use, std::size_t first, std::size_t last, Sequence sequence,
                               GlyphTest test) const {
    // As in other engines, only what follows a single glyph stays in its
    // syllable. Fonts are tested with that.
    const auto syllable = first == last ? syllable_of(use, first) : std::uint8_t{0};
    auto i = last;
    for (std::size_t k = 0; k < sequence.count; ++k) {
        const auto value = b_.u16(sequence.at + k * 2);
        const auto next = run_.next(use, i, false, syllable, [&](const Item &item) {
            return matches(test, value, item.glyph) ? Match::yes : Match::no;
        });
        if (!next)
            return false;
        i = *next;
    }
    return true;
}

bool LookupEngine::match_before(const LookupUse &use, std::size_t i, Sequence sequence, GlyphTest test) const {
    const auto syllable = syllable_of(use, i);
    for (std::size_t k = 0; k < sequence.count; ++k) {
        const auto value = b_.u16(sequence.at + k * 2);
        const auto previous = run_.previous(use, i, false, syllable, [&](const Item &item) {
            return matches(test, value, item.glyph) ? Match::yes : Match::no;
        });
        if (!previous)
            return false;
        i = *previous;
    }
    return true;
}

LookupEngine::Rule LookupEngine::read_rule(std::size_t at, bool chained, bool lists_first_glyph) const {
    Rule rule;
    if (chained) {
        rule.before = read_sequence(at);
        at = rule.before.end();
    }
    const std::size_t input = b_.u16(at);
    if (input == 0)
        invalid("contextual rule without input");
    // Without chaining the number of lookup records comes before the input.
    if (!chained)
        rule.records.count = b_.u16(at + 2);
    rule.input = {at + (chained ? 2 : 4), lists_first_glyph ? input : input - 1};
    b_.require(rule.input.at, rule.input.count * 2);
    at = rule.input.end();
    if (chained) {
        rule.after = read_sequence(at);
        rule.records.count = b_.u16(rule.after.end());
        at = rule.after.end() + 2;
    }
    rule.records.at = at;
    if (lists_first_glyph) {
        rule.input.at += 2;
        --rule.input.count;
    }
    return rule;
}

bool LookupEngine::match_rule(const LookupUse &use, std::size_t i, const Rule &rule,
                              const RuleTests &tests, std::vector<std::size_t> &matched) const {
    matched.assign(1, i);
    if (trial_ != Trial::off)
        return rule.input.count + 1 == run_.size() && match_input(use, rule.input, tests.input, matched) &&
               (trial_ == Trial::any_context || (rule.before.count == 0 && rule.after.count == 0));
    return match_input(use, rule.input, tests.input, matched) &&
           match_after(use, matched.front(), matched.back(), rule.after, tests.after) &&
           match_before(use, i, rule.before, tests.before);
}

std::optional<LookupEngine::Rule> LookupEngine::find_rule(const LookupUse &use, std::size_t set,
                                                          std::size_t i, bool chained, const RuleTests &tests,
                                                          std::vector<std::size_t> &matched) {
    const auto rules = read_sequence(set);
    for (std::size_t k = 0; k < rules.count; ++k) {
        run_.spend();
        const auto rule = read_rule(follow(b_, set, rules.at + k * 2, "rule"), chained, false);
        if (match_rule(use, i, rule, tests, matched))
            return rule;
    }
    return std::nullopt;
}

bool LookupEngine::apply_context(const LookupUse &use, std::size_t st, std::size_t i, int depth,
                                 bool chained) {
    using Kind = GlyphTest::Kind;
    const auto glyph = run_.items[i].glyph;
    std::vector<std::size_t> matched;
    std::optional<Rule> rule;
    switch (b_.u16(st)) {
    case 1: { // sets of rules by the first glyph
        const auto index = covered(st, glyph);
        if (!index)
            return false;
        if (*index >= b_.u16(st + 4))
            invalid("contextual coverage beyond its rule sets");
        const auto set = st + 6 + *index * 2;
        if (!b_.u16(set))
            return false;
        constexpr GlyphTest same{Kind::glyph};
        rule = find_rule(use, follow(b_, st, set, "rule set"), i, chained, {same, same, same}, matched);
        break;
    }
    case 2: { // sets of rules by the class of the first glyph
        if (!covered(st, glyph))
            return false;
        const auto classes = [&](std::size_t field) {
            return GlyphTest{Kind::glyph_class, follow(b_, st, field, "ClassDef")};
        };
        // Without a ClassDef every glyph around the input has class 0.
        const auto optional_classes = [&](std::size_t field) {
            return b_.u16(field) ? classes(field) : GlyphTest{Kind::glyph_class};
        };
        RuleTests tests{};
        if (chained)
            tests = {optional_classes(st + 4), classes(st + 6), optional_classes(st + 8)};
        else
            tests.input = classes(st + 4);
        const auto sets = st + (chained ? 10 : 6);
        const auto first_class = class_of(b_, tests.input.table, glyph);
        const auto set = sets + 2 + first_class * 2;
        if (first_class >= b_.u16(sets) || !b_.u16(set))
            return false;
        rule = find_rule(use, follow(b_, st, set, "class rule set"), i, chained, tests, matched);
        break;
    }
    case 3: { // one rule with a Coverage for every glyph
        const auto only = read_rule(st + 2, chained, true);
        const GlyphTest listed{Kind::coverage, st};
        if (matches(listed, b_.u16(only.input.at - 2), glyph) &&
            match_rule(use, i, only, {listed, listed, listed}, matched))
            rule = only;
        break;
    }
    default:
        invalid("unknown contextual lookup format");
    }
    if (!rule)
        return false;
    if (trial_ == Trial::off)
        apply_records(use, rule->records, std::move(matched), depth);
    return true;
}

void LookupEngine::apply_records(const LookupUse &use, Sequence records, std::vector<std::size_t> matched, int depth) {
    b_.require(records.at, records.count * 4);
    std::size_t end = matched.back() + 1;
    for (std::size_t r = 0; r < records.count; ++r) {
        const std::size_t index = b_.u16(records.at + r * 4), nested = b_.u16(records.at + r * 4 + 2);
        if (index >= matched.size())
            continue;
        const auto at = matched[index], size_before = run_.size();
        if (at >= size_before)
            continue; // an earlier record removed the glyph at the end of the run
        if (nested >= table_.lookups().size())
            invalid("nested lookup index out of range");
        auto inner = use;
        inner.lookup = &table_.lookups()[nested];
        inner.flag = inner.lookup->flag;
        if (!apply(inner, at, depth + 1))
            continue;
        if (run_.size() == size_before)
            continue;
        const auto later = matched.begin() + static_cast<std::ptrdiff_t>(index) + 1;
        if (run_.size() > size_before) {
            // Inserted glyphs join the matched ones and the others move on.
            const auto inserted = run_.size() - size_before;
            for (auto p = later; p != matched.end(); ++p)
                *p += inserted;
            std::vector<std::size_t> added(inserted);
            std::iota(added.begin(), added.end(), at + 1);
            matched.insert(later, added.begin(), added.end());
            end += inserted;
        } else {
            // As many matched glyphs leave as the lookup removed. It may have
            // removed glyphs behind the matched ones, but the search goes on
            // no earlier than here.
            const auto wanted = size_before - run_.size();
            const auto removed = end >= at + wanted ? wanted : end - at;
            end -= removed;
            const auto count = std::min(removed, static_cast<std::size_t>(matched.end() - later));
            matched.erase(later, later + static_cast<std::ptrdiff_t>(count));
            for (auto k = index + 1; k < matched.size(); ++k)
                matched[k] -= std::min(removed, matched[k]);
        }
    }
    next_ = std::min(end, run_.size());
}

} // namespace glyphometry::layout
