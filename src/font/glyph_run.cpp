#include "glyph_run.hpp"

#include <algorithm>
#include <stdexcept>

namespace glyphometry::layout {
namespace {
// Work allowed per input glyph, and how many times longer a run may grow. Far
// above what real fonts need.
constexpr std::size_t work_per_glyph = 4096, max_growth = 64;
} // namespace

GlyphRun::GlyphRun(const Gdef &gdef, std::span<const GlyphId> glyphs)
    : gdef_(gdef), max_items_(std::max<std::size_t>(glyphs.size(), 1) * max_growth),
      work_left_(std::max<std::size_t>(glyphs.size(), 1) * work_per_glyph) {
    items.reserve(glyphs.size());
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        Item item;
        item.cluster = i;
        set_glyph(item, glyphs[i]);
        // A mark belongs to the cluster of the character it follows.
        if (item.glyph_class == mark_glyph && !items.empty())
            item.cluster = items.back().cluster;
        items.push_back(item);
    }
}

void GlyphRun::spend() {
    if (work_left_ == 0)
        throw std::runtime_error("shaping stopped: the font's lookups do too much work");
    --work_left_;
}

void GlyphRun::set_glyph(Item &item, GlyphId glyph) const {
    item.glyph = glyph;
    item.glyph_class = gdef_.glyph_class(glyph);
    item.attach_class = gdef_.attach_class(glyph);
}

void GlyphRun::replace(std::size_t i, const std::vector<GlyphId> &glyphs) {
    if (items.size() - 1 + glyphs.size() > max_items_)
        throw std::runtime_error("shaping stopped: too many glyphs");
    std::vector<Item> replacements(glyphs.size(), items[i]);
    for (std::size_t k = 0; k < glyphs.size(); ++k)
        set_glyph(replacements[k], glyphs[k]);
    const auto at = items.erase(items.begin() + static_cast<std::ptrdiff_t>(i));
    items.insert(at, replacements.begin(), replacements.end());
}

bool GlyphRun::skipped(const LayoutTable::Lookup &lookup, const Item &item) const {
    switch (item.glyph_class) {
    case base_glyph:
        return lookup.flag & ignore_bases;
    case ligature_glyph:
        return lookup.flag & ignore_ligatures;
    case mark_glyph: {
        if (lookup.flag & ignore_marks)
            return true;
        if (lookup.mark_filtering_set)
            return !gdef_.in_mark_set(*lookup.mark_filtering_set, item.glyph);
        const unsigned type = (lookup.flag & mark_attachment_type) >> 8;
        return type && item.attach_class != type;
    }
    default:
        return false;
    }
}

std::optional<std::size_t> GlyphRun::next(const LayoutTable::Lookup &lookup, std::size_t i) const {
    for (++i; i < items.size(); ++i)
        if (!skipped(lookup, items[i]))
            return i;
    return std::nullopt;
}

std::optional<std::size_t> GlyphRun::previous(const LayoutTable::Lookup &lookup, std::size_t i) const {
    while (i-- > 0)
        if (!skipped(lookup, items[i]))
            return i;
    return std::nullopt;
}

} // namespace glyphometry::layout
