#include "lookup_engine.hpp"

#include <algorithm>
#include <utility>

namespace glyphometry::layout {

using sfnt::invalid;

namespace {
constexpr int max_nesting = 6;
}

LookupEngine::LookupEngine(GlyphRun &run, const LayoutTable &table) : run_(run), table_(table), b_{table.bytes()} {}

bool LookupEngine::apply(const LayoutTable::Lookup &lookup, std::size_t i, int depth) {
    if (depth > max_nesting)
        return false;
    for (const auto subtable : lookup.subtables) {
        run_.spend();
        if (apply_subtable(lookup, subtable, i, depth))
            return true;
    }
    return false;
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

bool LookupEngine::match_after(const LayoutTable::Lookup &lookup, std::size_t i, Sequence sequence, GlyphTest test,
                               std::vector<std::size_t> *matched) const {
    for (std::size_t k = 0; k < sequence.count; ++k) {
        const auto next = run_.next(lookup, i);
        if (!next || !matches(test, b_.u16(sequence.at + k * 2), run_.items[*next].glyph))
            return false;
        i = *next;
        if (matched)
            matched->push_back(i);
    }
    return true;
}

bool LookupEngine::match_before(const LayoutTable::Lookup &lookup, std::size_t i, Sequence sequence,
                                GlyphTest test) const {
    for (std::size_t k = 0; k < sequence.count; ++k) {
        const auto previous = run_.previous(lookup, i);
        if (!previous || !matches(test, b_.u16(sequence.at + k * 2), run_.items[*previous].glyph))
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

bool LookupEngine::match_rule(const LayoutTable::Lookup &lookup, std::size_t i, const Rule &rule,
                              const RuleTests &tests, std::vector<std::size_t> &matched) const {
    matched.assign(1, i);
    return match_after(lookup, i, rule.input, tests.input, &matched) &&
           match_before(lookup, i, rule.before, tests.before) &&
           match_after(lookup, matched.back(), rule.after, tests.after);
}

std::optional<LookupEngine::Rule> LookupEngine::find_rule(const LayoutTable::Lookup &lookup, std::size_t set,
                                                          std::size_t i, bool chained, const RuleTests &tests,
                                                          std::vector<std::size_t> &matched) {
    const auto rules = read_sequence(set);
    for (std::size_t k = 0; k < rules.count; ++k) {
        run_.spend();
        const auto rule = read_rule(follow(b_, set, rules.at + k * 2, "rule"), chained, false);
        if (match_rule(lookup, i, rule, tests, matched))
            return rule;
    }
    return std::nullopt;
}

bool LookupEngine::apply_context(const LayoutTable::Lookup &lookup, std::size_t st, std::size_t i, int depth,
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
        rule = find_rule(lookup, follow(b_, st, set, "rule set"), i, chained, {same, same, same}, matched);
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
        rule = find_rule(lookup, follow(b_, st, set, "class rule set"), i, chained, tests, matched);
        break;
    }
    case 3: { // one rule with a Coverage for every glyph
        const auto only = read_rule(st + 2, chained, true);
        const GlyphTest listed{Kind::coverage, st};
        if (matches(listed, b_.u16(only.input.at - 2), glyph) &&
            match_rule(lookup, i, only, {listed, listed, listed}, matched))
            rule = only;
        break;
    }
    default:
        invalid("unknown contextual lookup format");
    }
    if (!rule)
        return false;
    apply_records(rule->records, std::move(matched), depth);
    return true;
}

void LookupEngine::apply_records(Sequence records, std::vector<std::size_t> matched, int depth) {
    b_.require(records.at, records.count * 4);
    std::size_t end = matched.back() + 1;
    for (std::size_t r = 0; r < records.count; ++r) {
        const std::size_t sequence_index = b_.u16(records.at + r * 4), nested = b_.u16(records.at + r * 4 + 2);
        if (sequence_index >= matched.size())
            continue;
        const auto at = matched[sequence_index], size_before = run_.size();
        if (at >= run_.size())
            continue; // an earlier record removed the glyph at the end of the run
        if (nested >= table_.lookups().size())
            invalid("nested lookup index out of range");
        const auto &lookup = table_.lookups()[nested];
        if (run_.skipped(lookup, run_.items[at]) || !apply(lookup, at, depth + 1))
            continue;
        const auto growth = static_cast<std::ptrdiff_t>(run_.size()) - static_cast<std::ptrdiff_t>(size_before);
        if (growth == 0)
            continue;
        // The glyphs written at this position end here. A nested ligature can
        // take glyphs from beyond the matched ones, but the lookup goes on
        // behind it.
        const bool removed = growth < 0 && next_ == at;
        const auto written = static_cast<std::ptrdiff_t>(at) + (removed ? 0 : 1);
        end = static_cast<std::size_t>(std::max(static_cast<std::ptrdiff_t>(end) + growth, written));
        // A removed glyph leaves the matched positions, inserted ones join
        // them, and the later positions move along.
        const auto size = static_cast<std::ptrdiff_t>(run_.size());
        std::vector<std::size_t> moved(matched.begin(), matched.begin() + static_cast<std::ptrdiff_t>(sequence_index));
        const auto inserted = std::max<std::ptrdiff_t>(growth, 0);
        for (auto p = static_cast<std::ptrdiff_t>(at); p < std::min(written + inserted, size); ++p)
            moved.push_back(static_cast<std::size_t>(p));
        for (std::size_t k = sequence_index + 1; k < matched.size(); ++k) {
            const auto position = static_cast<std::ptrdiff_t>(matched[k]) + growth;
            if (position >= written && position < size)
                moved.push_back(static_cast<std::size_t>(position));
        }
        matched = std::move(moved);
    }
    next_ = std::min(end, run_.size());
}

} // namespace glyphometry::layout
