#include "glyph_closure.hpp"

#include "color_tables.hpp"
#include "layout_data.hpp"
#include <glyphometry/layout.hpp>

#include <algorithm>
#include <span>
#include <variant>

namespace glyphometry::sfnt {
namespace {

// Glyphs that can turn into others once all of them are there.
struct Rule {
    std::vector<GlyphId> from, to;
};

void read_rules(const LayoutTable &table, std::size_t lookup, std::size_t glyph_count, std::vector<Rule> &out) {
    const auto &info = table.lookups()[lookup];
    if (info.type == 1) {
        for (const auto &[from, to] : table.single_substitutions(lookup))
            out.push_back({{from}, {to}});
        return;
    }
    if (info.type == 4) {
        for (const auto &ligature : table.ligatures(lookup))
            out.push_back({ligature.components, {ligature.glyph}});
        return;
    }
    if (info.type != 2 && info.type != 3 && info.type != 8)
        return; // contextual types only run the others
    const Bytes b{table.bytes()};
    for (const auto at : info.subtables) {
        if (b.u16(at) != 1)
            invalid("GSUB subtable format");
        const auto coverage = layout::follow(b, at, at + 2, "Coverage");
        // Type 8 lists its substitutes after the coverages around the glyph.
        std::size_t list = at + 4;
        if (info.type == 8)
            for (int side = 0; side < 2; ++side)
                list += 2 + 2 * std::size_t{b.u16(list)};
        const std::size_t count = b.u16(list);
        for (std::size_t glyph = 0; glyph < glyph_count; ++glyph) {
            const auto id = static_cast<GlyphId>(glyph);
            const auto index = layout::coverage_index(b, coverage, id);
            if (!index || *index >= count)
                continue;
            Rule rule{{id}, {}};
            if (info.type == 8) {
                rule.to.push_back(b.u16(list + 2 + 2 * *index));
            } else {
                const auto made = layout::follow(b, at, list + 2 + 2 * *index, "substitutes");
                for (std::size_t i = 0; i < b.u16(made); ++i)
                    rule.to.push_back(b.u16(made + 2 + 2 * i));
            }
            out.push_back(std::move(rule));
        }
    }
}

void add_paint(const Paint &paint, std::vector<bool> &glyphs) {
    if (const auto *outline = std::get_if<Paint::Outline>(&paint.step))
        glyphs.at(outline->glyph) = true;
    if (const auto *glyph = std::get_if<Paint::Glyph>(&paint.step))
        glyphs.at(glyph->glyph) = true;
    for (const auto &below : paint.below)
        add_paint(below, glyphs);
}

} // namespace

void add_substitutes(Bytes gsub, std::vector<bool> &glyphs) {
    const LayoutTable table(gsub.data, LayoutTable::Kind::substitution);
    std::vector<Rule> rules;
    for (std::size_t i = 0; i < table.lookups().size(); ++i)
        read_rules(table, i, glyphs.size(), rules);
    const auto marked = [&](GlyphId glyph) { return glyph < glyphs.size() && glyphs[glyph]; };
    // Every pass drops the rules it has used, until one uses none.
    for (std::size_t before = rules.size() + 1; rules.size() < before;) {
        before = rules.size();
        std::erase_if(rules, [&](const Rule &rule) {
            if (!std::all_of(rule.from.begin(), rule.from.end(), marked))
                return false;
            for (const auto glyph : rule.to) {
                if (glyph >= glyphs.size())
                    invalid("GSUB substitute outside the font");
                glyphs[glyph] = true;
            }
            return true;
        });
    }
}

void add_color_layers(Bytes colr, std::vector<bool> &glyphs) {
    const ColorLayers layers(colr, static_cast<unsigned>(glyphs.size()));
    const auto start = glyphs;
    for (std::size_t glyph = 0; glyph < start.size(); ++glyph)
        if (start[glyph]) {
            const auto id = static_cast<GlyphId>(glyph);
            for (const auto &layer : layers.layers(id))
                glyphs[layer.glyph] = true;
            if (const auto paint = layers.paint(id, nullptr))
                add_paint(*paint, glyphs);
        }
}

std::vector<std::size_t> component_fields(Bytes glyph) {
    std::vector<std::size_t> out;
    if (!glyph.size() || glyph.i16(0) >= 0)
        return out;
    constexpr unsigned wide = 1, scale = 8, more = 0x20, two_scales = 0x40, matrix = 0x80;
    for (std::size_t at = 10;;) {
        const auto flags = glyph.u16(at);
        out.push_back(at + 2);
        at += 4 + (flags & wide ? 4 : 2) + (flags & scale ? 2 : flags & two_scales ? 4 : flags & matrix ? 8 : 0);
        if (!(flags & more))
            return out;
    }
}

void add_components(Bytes glyf, const GlyphOffsets &offsets, std::vector<bool> &glyphs) {
    std::vector<std::size_t> open;
    for (std::size_t glyph = 0; glyph < glyphs.size(); ++glyph)
        if (glyphs[glyph])
            open.push_back(glyph);
    while (!open.empty()) {
        const auto glyph = open.back();
        open.pop_back();
        const auto data = glyf.slice(offsets[glyph], offsets[glyph + 1] - offsets[glyph]);
        for (const auto field : component_fields(data)) {
            const std::size_t component = data.u16(field);
            if (component >= glyphs.size())
                invalid("composite glyph id");
            if (!glyphs[component]) {
                glyphs[component] = true;
                open.push_back(component);
            }
        }
    }
}

} // namespace glyphometry::sfnt
