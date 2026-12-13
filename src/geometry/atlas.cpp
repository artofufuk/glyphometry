#include <glyphometry/atlas.hpp>
#include "grid_validation.hpp"

#include <algorithm>
#include <bit>
#include <iterator>
#include <stdexcept>

namespace glyphometry {
namespace {
using Budget = detail::ComparisonBudget;
using U = std::uint64_t;
using I = std::int64_t;

struct Cell {
    std::int16_t tick;
    AtlasRun run;
};

void check_bits(std::int32_t value, const Budget &budget) {
    const U magnitude = value < 0 ? static_cast<U>(-I{value}) : static_cast<U>(value);
    auto &bits = budget.stats.max_input_bits;
    bits = std::max<std::size_t>(bits, std::bit_width(magnitude));
    if (bits > budget.limits.max_coordinate_bits)
        throw StopReason::coordinate_bits;
}

std::vector<std::int16_t> location(const FixedFont &font, const AtlasOptions &options, const Budget &budget) {
    const auto n = font.axis_count();
    if (options.axis >= n || (!options.fixed.empty() && options.fixed.size() != n))
        throw std::invalid_argument("Invalid atlas axis or location dimension");
    const auto &axis = font.axis(options.axis);
    const auto [first, last] = options.range;
    if (first < axis.minimum || last > axis.maximum || first > last)
        throw std::invalid_argument("Atlas interval outside the design axis");
    check_bits(first, budget);
    check_bits(last, budget);
    std::vector<std::int16_t> ticks(n);
    for (std::size_t i = 0; i < n; ++i) {
        if (i == options.axis || options.fixed.empty())
            continue;
        const auto &a = font.axis(i);
        const auto value = options.fixed[i];
        if (value < a.minimum || value > a.maximum)
            throw std::invalid_argument("Atlas coordinate outside the design axis");
        check_bits(value, budget);
        ticks[i] = font.normalize(i, value);
    }
    return ticks;
}

// Find the end of a cell in user space. Jumping to its successor avoids
// emitting skipped ticks. A 64-bit sentinel admits the full signed domain.
std::vector<Cell> partition(const FixedFont &font, const AtlasOptions &options, const Budget &budget) {
    const auto axis = options.axis;
    const I end = I{options.range.last} + 1;
    std::vector<Cell> cells;
    for (I start = options.range.first; start < end;) {
        budget.visit();
        const auto first = static_cast<std::int32_t>(start);
        const auto tick = font.normalize(axis, first);
        I lo = start + 1, hi = end;
        while (lo < hi) {
            const I mid = lo + (hi - lo) / 2;
            if (font.normalize(axis, static_cast<std::int32_t>(mid)) == tick)
                lo = mid + 1;
            else
                hi = mid;
        }
        cells.push_back({tick, {{first, static_cast<std::int32_t>(lo - 1)}}});
        start = lo;
    }
    return cells;
}

void extend(GridBox &box, const GridBox &b) {
    box.xmin = std::min(box.xmin, b.xmin);
    box.ymin = std::min(box.ymin, b.ymin);
    box.xmax = std::max(box.xmax, b.xmax);
    box.ymax = std::max(box.ymax, b.ymax);
}

void account(AtlasRun &run, GlyphId glyph, GridBox frame, GridBox box) {
    const auto side = [&](I high, I low, AtlasEdge edge) {
        if (high <= low)
            return;
        // The positive difference can exceed INT64_MAX for external frames.
        const U needed = static_cast<U>(high) - static_cast<U>(low);
        if (needed > run.padding || (needed == run.padding && glyph < run.glyph)) {
            run.padding = needed;
            run.glyph = glyph;
            run.edge = edge;
        }
    };
    side(frame.xmin, box.xmin, AtlasEdge::left);
    side(frame.ymin, box.ymin, AtlasEdge::bottom);
    side(box.xmax, frame.xmax, AtlasEdge::right);
    side(box.ymax, frame.ymax, AtlasEdge::top);
}

AtlasBounds scan(const FixedGlyph &glyph, const AtlasSlot &slot, std::span<Cell> cells,
                 std::vector<std::int16_t> &ticks, std::size_t axis, const Budget &budget) {
    detail::validate_grid(glyph, slot.frame.value_or(GridBox{}), budget);
    std::vector<FixedPoint> points(glyph.point_count());
    const auto evaluate = [&](const Cell &cell) {
        budget.visit(glyph.evaluation_work() + points.size() + 1);
        ticks[axis] = cell.tick;
        glyph.evaluate(ticks, points);
        return grid_bounds(points, glyph.flags(), glyph.ends());
    };
    const auto first = evaluate(cells.front());
    // Contour topology does not vary with the axis. Isolated anchors have no trace.
    if (!first)
        return {slot.glyph, slot.frame, std::nullopt};
    const auto last = cells.size() == 1 ? first : evaluate(cells.back());
    GridBox envelope = *first;
    extend(envelope, last.value());
    const auto frame = slot.frame.value_or(envelope);
    account(cells.front().run, slot.glyph, frame, *first);
    if (cells.size() > 1)
        account(cells.back().run, slot.glyph, frame, *last);
    for (std::size_t i = 1; i + 1 < cells.size(); ++i) {
        const auto box = evaluate(cells[i]).value();
        extend(envelope, box);
        account(cells[i].run, slot.glyph, frame, box);
    }
    return {slot.glyph, frame, envelope};
}

bool better(const AtlasBand &a, const AtlasBand &b) {
    if (a.count() != b.count())
        return a.count() > b.count();
    return a.range.first < b.range.first;
}

// At level p every maximal safe band ends just before and starts just
// after blockers strictly higher than p. Keep unresolved levels in
// decreasing order, sharing the earliest start among equal heights.
std::vector<AtlasBand> build_frontier(std::span<const AtlasRun> runs, const Budget &budget) {
    struct Active {
        std::int32_t first;
        U padding;
    };
    std::vector<Active> active;
    std::vector<AtlasBand> bands;
    for (const auto &run : runs) {
        budget.visit();
        auto first = run.range.first;
        while (!active.empty() && active.back().padding <= run.padding) {
            const auto level = active.back();
            active.pop_back();
            first = level.first;
            if (level.padding < run.padding)
                bands.push_back({{first, run.range.first - 1}, level.padding});
        }
        active.push_back({first, run.padding});
    }
    for (const auto &level : active)
        bands.push_back({{level.first, runs.back().range.last}, level.padding});
    std::sort(bands.begin(), bands.end(), [](const AtlasBand &a, const AtlasBand &b) {
        return a.padding == b.padding ? better(a, b) : a.padding < b.padding;
    });
    // Keep the first (best) band at each threshold only when it changes
    // the optimum. Equal counts matter if the earlier interval wins.
    std::size_t kept = 0;
    for (const auto &band : bands) {
        if (!kept || better(band, bands[kept - 1]))
            bands[kept++] = band;
    }
    bands.resize(kept);
    return bands;
}
} // namespace

std::uint64_t AtlasBand::count() const noexcept {
    return static_cast<U>(I{range.last} - range.first + 1);
}

std::optional<AtlasBand> AtlasProfile::widest(std::uint64_t padding) const {
    const auto after = std::ranges::upper_bound(frontier, padding, {}, &AtlasBand::padding);
    if (after == frontier.begin())
        return std::nullopt;
    return *std::prev(after);
}

std::optional<AtlasBand> AtlasProfile::fit(std::uint64_t count) const {
    if (!count)
        throw std::invalid_argument("An atlas band must contain at least one setting");
    const auto first = std::ranges::lower_bound(frontier, count, {}, &AtlasBand::count);
    if (first == frontier.end())
        return std::nullopt;
    return *first;
}

std::vector<FixedRange> AtlasProfile::safe_ranges(std::uint64_t padding) const {
    std::vector<FixedRange> ranges;
    for (const auto &run : runs) {
        if (run.padding > padding)
            continue;
        if (!ranges.empty() && I{ranges.back().last} + 1 == run.range.first)
            ranges.back().last = run.range.last;
        else
            ranges.push_back(run.range);
    }
    return ranges;
}

AtlasRun AtlasProfile::required(FixedRange range) const {
    if (runs.empty() || range.first > range.last || range.first < runs.front().range.first ||
        range.last > runs.back().range.last)
        throw std::invalid_argument("Expected an interval inside the scanned atlas range");
    auto it = std::ranges::lower_bound(runs, range.first, {}, [](const AtlasRun &r) { return r.range.last; });
    auto worst = *it;
    for (++it; it != runs.end() && it->range.first <= range.last; ++it)
        if (it->padding > worst.padding)
            worst = *it;
    worst.range.first = std::max(worst.range.first, range.first);
    worst.range.last = std::min(worst.range.last, range.last);
    return worst;
}

AtlasResult atlas_profile(const FixedFont &font, std::span<const AtlasSlot> slots, const AtlasOptions &options,
                          const ComparisonLimits &limits, std::stop_token stop) {
    AtlasResult result;
    const Budget budget{limits, stop, result.stats};
    if (slots.empty() || slots.size() > font.face().glyph_count())
        throw std::invalid_argument("Expected one or more distinct atlas glyphs");
    try {
        budget.visit(slots.size());
        auto ticks = location(font, options, budget);
        std::vector<bool> seen(font.face().glyph_count());
        for (const auto &slot : slots) {
            if (slot.glyph >= seen.size())
                throw std::out_of_range("Atlas glyph outside the font inventory");
            if (seen[slot.glyph])
                throw std::invalid_argument("Duplicate atlas glyph");
            seen[slot.glyph] = true;
            if (slot.frame && (slot.frame->xmin > slot.frame->xmax || slot.frame->ymin > slot.frame->ymax))
                throw std::invalid_argument("Invalid atlas frame");
        }
        auto cells = partition(font, options, budget);
        AtlasProfile profile;
        profile.positions = cells.size();
        profile.slots.reserve(slots.size());
        for (const auto &slot : slots) {
            budget.visit();
            const auto glyph = font.fixed_glyph(slot.glyph, options.ppem_scale);
            profile.scale = glyph.scale();
            profile.slots.push_back(scan(glyph, slot, cells, ticks, options.axis, budget));
        }
        for (const auto &cell : cells) {
            auto &runs = profile.runs;
            const auto &r = cell.run;
            if (!runs.empty() && r.padding == runs.back().padding && r.glyph == runs.back().glyph &&
                r.edge == runs.back().edge)
                runs.back().range.last = r.range.last;
            else
                runs.push_back(r);
        }
        profile.frontier = build_frontier(profile.runs, budget);
        budget.visit();
        result.profile = std::move(profile);
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}

} // namespace glyphometry
