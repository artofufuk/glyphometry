#include <glyphometry/shaper.hpp>

#include "glyph_run.hpp"
#include "layout_data.hpp"
#include "positioning.hpp"
#include "substitution.hpp"

#include <algorithm>
#include <set>
#include <utility>

namespace glyphometry {
namespace {

const LayoutTable::Language *find_language(const LayoutTable &table, const ShapeOptions &options) {
    const auto find = [&](const std::string &script, const std::string &language) {
        const auto &all = table.languages();
        const auto found = std::find_if(all.begin(), all.end(), [&](const auto &l) {
            return l.script == script && l.language == language;
        });
        return found == all.end() ? nullptr : &*found;
    };
    for (const auto &script : {options.script, std::string("DFLT"), std::string("dflt"), std::string("latn")})
        for (const auto &language : {options.language, std::string("dflt")})
            if (const auto *found = find(script, language))
                return found;
    return nullptr;
}

std::set<std::size_t> selected_lookups(const LayoutTable &table, const ShapeOptions &options) {
    std::set<std::size_t> lookups;
    const auto *language = find_language(table, options);
    if (!language)
        return lookups;
    const auto add = [&](const LayoutTable::Feature &feature) {
        lookups.insert(feature.lookups.begin(), feature.lookups.end());
    };
    if (language->required_feature)
        add(table.features().at(*language->required_feature));
    for (const auto index : language->features) {
        const auto &feature = table.features().at(index);
        if (std::find(options.features.begin(), options.features.end(), feature.tag) != options.features.end())
            add(feature);
    }
    return lookups;
}

} // namespace

Shaper::Shaper(Tables tables)
    : gdef_(tables.gdef.begin(), tables.gdef.end()), cmap_(std::move(tables.cmap)), advance_(std::move(tables.advance)) {
    if (!tables.gsub.empty())
        gsub_.emplace(tables.gsub, LayoutTable::Kind::substitution);
    if (!tables.gpos.empty())
        gpos_.emplace(tables.gpos, LayoutTable::Kind::positioning);
    (void)layout::Gdef{gdef_}; // reject a malformed header now
    if (!advance_)
        advance_ = [](GlyphId) { return 0u; };
}

std::vector<std::pair<bool, std::size_t>> Shaper::plan(const ShapeOptions &options) const {
    std::vector<std::pair<bool, std::size_t>> out;
    if (gsub_)
        for (const auto lookup : selected_lookups(*gsub_, options))
            out.emplace_back(false, lookup);
    if (gpos_)
        for (const auto lookup : selected_lookups(*gpos_, options))
            out.emplace_back(true, lookup);
    return out;
}

std::vector<ShapedGlyph> Shaper::shape(std::u32string_view text, const ShapeOptions &options) const {
    std::vector<GlyphId> glyphs;
    glyphs.reserve(text.size());
    for (const auto c : text)
        glyphs.push_back(cmap_ ? cmap_(static_cast<std::uint32_t>(c)).value_or(0) : 0);
    return shape_glyphs(glyphs, options);
}

std::vector<ShapedGlyph> Shaper::shape_glyphs(std::span<const GlyphId> glyphs, const ShapeOptions &options) const {
    const layout::Gdef gdef{gdef_};
    layout::GlyphRun run(gdef, glyphs);
    if (gsub_) {
        layout::Substitution substitution(run, *gsub_, options.alternate);
        for (const auto lookup : selected_lookups(*gsub_, options))
            substitution.apply_lookup(lookup);
    }

    std::vector<layout::Position> positions(run.size());
    for (std::size_t i = 0; i < run.size(); ++i)
        positions[i].x_advance = static_cast<std::int32_t>(advance_(run.items[i].glyph));
    if (gpos_) {
        layout::Positioning positioning(run, *gpos_, positions);
        for (const auto lookup : selected_lookups(*gpos_, options))
            positioning.apply_lookup(lookup);
    }
    // Marks take no room of their own once positioned.
    for (std::size_t i = 0; i < run.size(); ++i)
        if (run.items[i].glyph_class == layout::mark_glyph)
            positions[i].x_advance = positions[i].y_advance = 0;
    layout::place_attachments(positions);

    std::vector<ShapedGlyph> out;
    out.reserve(run.size());
    for (std::size_t i = 0; i < run.size(); ++i) {
        const auto &p = positions[i];
        out.push_back({run.items[i].glyph, run.items[i].cluster, p.x_advance, p.y_advance, p.x_offset, p.y_offset});
    }
    return out;
}

} // namespace glyphometry
