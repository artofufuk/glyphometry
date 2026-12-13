#include "atlas.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace glyphometry::cli {
namespace {

const char *edge_name(AtlasEdge edge) {
    switch (edge) {
    case AtlasEdge::none: return "none";
    case AtlasEdge::left: return "left";
    case AtlasEdge::bottom: return "bottom";
    case AtlasEdge::right: return "right";
    case AtlasEdge::top: return "top";
    }
    throw std::logic_error("Unknown atlas edge");
}

std::string user(std::int32_t value) {
    return Rational(value, 65536).str();
}

json::array interval(FixedRange range) {
    return {user(range.first), user(range.last)};
}

json::value bounds(const std::optional<GridBox> &box, unsigned scale) {
    if (!box)
        return nullptr;
    const auto units = [&](auto n) { return Rational(n, scale).str(); };
    return json::array{units(box->xmin), units(box->ymin), units(box->xmax), units(box->ymax)};
}

} // namespace

int print_atlas(const Font &font, const AtlasProfile &profile, std::string_view axis,
                json::object query, const AtlasOutput &options) {
    const auto widest = profile.widest(options.padding);
    const auto fit = profile.fit(options.settings);
    if (!fit || profile.runs.empty())
        throw std::logic_error("Incomplete atlas profile");
    const auto units = [&](std::uint64_t n) { return Rational(n, profile.scale).str(); };
    const auto peak = std::max_element(profile.runs.begin(), profile.runs.end(),
        [](const AtlasRun &a, const AtlasRun &b) { return a.padding < b.padding; });
    const bool fits = fit->padding <= options.padding;
    if (options.machine) {
        const auto band = [&](const AtlasBand &b) {
            return json::object{{"user", interval(b.range)}, {"settings", b.count()}, {"padding", units(b.padding)}};
        };
        json::array slots, runs, frontier;
        for (const auto &slot : profile.slots)
            slots.emplace_back(json::object{{"gid", slot.glyph}, {"frame", bounds(slot.frame, profile.scale)},
                                            {"envelope", bounds(slot.envelope, profile.scale)}});
        for (const auto &run : profile.runs) {
            json::object row{{"user", interval(run.range)}, {"padding", units(run.padding)}};
            if (run.padding) {
                row["gid"] = run.glyph;
                row["edge"] = edge_name(run.edge);
            }
            runs.emplace_back(std::move(row));
        }
        for (const auto &choice : profile.frontier)
            frontier.emplace_back(band(choice));
        query["padding"] = units(options.padding);
        query["span"] = Rational(options.settings - 1, 65536).str();
        const json::object report{
            {"schema", "glyphometry.atlas/1"}, {"sha256", font.sha256()}, {"units_per_em", font.units_per_em()},
            {"query", std::move(query)}, {"axis", std::string(axis)}, {"scale", profile.scale},
            {"positions", profile.positions}, {"glyphs", profile.slots.size()}, {"fits", fits},
            {"full_padding", units(peak->padding)}, {"widest", widest ? json::value(band(*widest)) : json::value(nullptr)},
            {"fit", band(*fit)}, {"slots", std::move(slots)}, {"runs", std::move(runs)}, {"frontier", std::move(frontier)}};
        std::cout << json::serialize(report) << '\n';
    } else {
        const auto show = [&](FixedRange range) { std::cout << user(range.first) << ".." << user(range.last); };
        std::cout << axis << "  " << profile.slots.size() << (profile.slots.size() == 1 ? " glyph  " : " glyphs  ")
                  << profile.positions << (profile.positions == 1 ? " reachable tick\n" : " reachable ticks\n")
                  << "widest at padding " << units(options.padding) << "  ";
        if (widest)
            show(widest->range);
        else
            std::cout << "none";
        std::cout << "\nminimum padding for span " << Rational(options.settings - 1, 65536)
                  << "  " << units(fit->padding) << "  ";
        show(fit->range);
        std::cout << "\nfull range padding " << units(peak->padding);
        if (peak->padding) {
            std::cout << "  gid " << peak->glyph << "  " << edge_name(peak->edge) << "  ";
            show(peak->range);
        }
        std::cout << '\n';
    }
    return options.ci && !fits ? 1 : 0;
}

} // namespace glyphometry::cli
