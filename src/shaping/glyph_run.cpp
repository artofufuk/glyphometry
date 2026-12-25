#include "glyph_run.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace glyphometry::layout {
namespace {
// Work allowed per input glyph with a minimum for short runs, and how many
// times longer a run may grow. Far above what real fonts need.
constexpr std::size_t work_per_glyph = 4096, least_work = 65536, max_growth = 64;
} // namespace

LookupUse::LookupUse(const LayoutTable &table, std::size_t index, Mask features)
    : lookup(&table.lookups().at(index)), flag(lookup->flag),
      positioning(table.kind() == LayoutTable::Kind::positioning), mask(features) {}

void merge_clusters(std::vector<Item> &items, std::size_t begin, std::size_t end) {
    end = std::min(end, items.size());
    if (begin + 1 >= end)
        return;
    auto cluster = items[begin].cluster;
    for (std::size_t i = begin; i < end; ++i)
        cluster = std::min(cluster, items[i].cluster);
    while (end < items.size() && items[end - 1].cluster == items[end].cluster && items[end].cluster != cluster)
        ++end;
    while (begin > 0 && items[begin - 1].cluster == items[begin].cluster && items[begin].cluster != cluster)
        --begin;
    for (std::size_t i = begin; i < end; ++i)
        items[i].cluster = cluster;
}

GlyphRun::GlyphRun(const Gdef &gdef, std::vector<Item> characters)
    : items(std::move(characters)), gdef_(gdef), max_items_(std::max<std::size_t>(items.size(), 1) * max_growth),
      work_left_(std::max(items.size() * work_per_glyph, least_work)) {
    for (auto &item : items)
        classify(item);
}

void GlyphRun::classify(Item &item) const {
    item.glyph_class = gdef_.glyph_class(item.glyph);
    item.attach_class = gdef_.attach_class(item.glyph);
}

void GlyphRun::spend() {
    if (work_left_ == 0)
        throw std::runtime_error("shaping stopped: the font's lookups do too much work");
    --work_left_;
}

void GlyphRun::guess_classes() {
    // Ignorable characters are never marks: a lookup that skips marks would
    // treat them unlike the characters around them.
    for (auto &item : items) {
        const bool mark = item.category == unicode::Category::nonspacing_mark && !item.ignorable;
        item.glyph_class = mark ? mark_glyph : base_glyph;
    }
}

void GlyphRun::set_glyph(Item &item, GlyphId glyph, unsigned guess) const {
    item.glyph = glyph;
    item.substituted = true;
    item.ignorable = item.hidden = false;
    if (gdef_.has_classes()) {
        classify(item);
    } else if (guess) {
        item.glyph_class = guess;
    }
}

void GlyphRun::replace(std::size_t i, const std::vector<GlyphId> &glyphs) {
    if (items.size() - 1 + glyphs.size() > max_items_)
        throw std::runtime_error("shaping stopped: too many glyphs");
    if (glyphs.empty()) {
        erase(i);
        return;
    }
    const unsigned guess = items[i].glyph_class == ligature_glyph ? base_glyph : 0;
    std::vector<Item> replacements(glyphs.size(), items[i]);
    for (std::size_t k = 0; k < glyphs.size(); ++k) {
        auto &item = replacements[k];
        if (glyphs.size() > 1) {
            // A glyph that hangs on a ligature keeps its place there.
            if (!item.ligature)
                item.component = static_cast<unsigned>(k);
            item.multiplied = true;
        }
        set_glyph(item, glyphs[k], glyphs.size() > 1 ? guess : 0);
    }
    items[i] = replacements.front();
    items.insert(iterator_at(items, i + 1), replacements.begin() + 1, replacements.end());
}

// The cluster of a deleted glyph lives on in a neighbour.
void GlyphRun::erase(std::size_t i) {
    const auto cluster = items[i].cluster;
    const bool alone = (i + 1 >= items.size() || items[i + 1].cluster != cluster) &&
                       (i == 0 || items[i - 1].cluster != cluster);
    if (alone) {
        if (i > 0) {
            const auto before = items[i - 1].cluster;
            if (cluster < before)
                for (auto k = i; k-- > 0 && items[k].cluster == before;)
                    items[k].cluster = cluster;
        } else if (items.size() > 1) {
            merge_clusters(items, 0, 2);
        }
    }
    items.erase(iterator_at(items, i));
}

bool GlyphRun::skipped(const LookupUse &use, const Item &item) const {
    switch (item.glyph_class) {
    case base_glyph:
        return use.flag & ignore_bases;
    case ligature_glyph:
        return use.flag & ignore_ligatures;
    case mark_glyph: {
        if (use.flag & ignore_marks)
            return true;
        if (const auto set = use.lookup->mark_filtering_set)
            return !gdef_.in_mark_set(*set, item.glyph);
        const unsigned type = (use.flag & mark_attachment_type) >> 8;
        return type && item.attach_class != type;
    }
    default:
        return false;
    }
}

Match GlyphRun::passed_over(const LookupUse &use, const Item &item, bool input) const {
    if (skipped(use, item))
        return Match::yes;
    if (!item.ignorable)
        return Match::no;
    // Positioning never sees joiners. Substitution sees ZWNJ in its input, and
    // ZWJ too when the feature asks for it.
    const bool past_non_joiner = use.positioning || (!input && use.skip_non_joiner);
    const bool past_joiner = !input || use.skip_joiner;
    const bool pass = (past_non_joiner || !item.non_joiner) && (past_joiner || !item.joiner) &&
                      (use.positioning || !item.hidden);
    return pass ? Match::maybe : Match::no;
}

} // namespace glyphometry::layout
