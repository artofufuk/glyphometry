#include "ink_sweep.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>

namespace glyphometry::ink {
namespace {

struct Line {
    Rational ymin, ymax, slope, intercept, xmin, xmax;
    Winding increment;

    Rational x(const Rational &y) const { return slope * y + intercept; }
};

struct Crossing {
    Rational x;
    Winding increment;
};

using Active = std::vector<const Line *>;

void expire(Active &active, const Rational &y) {
    std::erase_if(active, [&](const Line *line) { return line->ymax <= y; });
}

// A crossing of two non-horizontal chords can change their order only
// inside the common open height range. Endpoint heights are already cuts.
std::set<Rational> cuts(const std::vector<Line> &lines, const detail::ComparisonBudget &budget) {
    std::set<Rational> events;
    Active active;
    for (const auto &line : lines) {
        events.insert(line.ymin);
        events.insert(line.ymax);
        expire(active, line.ymin);
        for (auto other : active) {
            budget.visit();
            if (line.xmax < other->xmin || other->xmax < line.xmin || line.slope == other->slope)
                continue;
            const Rational y = budget.bounded((other->intercept - line.intercept) / (line.slope - other->slope));
            if (y > line.ymin && y < std::min(line.ymax, other->ymax)) {
                if (events.size() >= 262144)
                    throw StopReason::polygon_slab_limit;
                events.insert(y);
            }
        }
        active.push_back(&line);
    }
    return events;
}

} // namespace

Partition sweep(const std::vector<Edge> &edges, bool clipped, const detail::ComparisonBudget &budget) {
    std::vector<Line> lines;
    for (const auto &[a, b, count] : edges) {
        if (a.y == b.y)
            continue;
        const Rational slope = budget.bounded((b.x - a.x) / (b.y - a.y));
        Line line{std::min(a.y, b.y), std::max(a.y, b.y), slope, budget.bounded(a.x - slope * a.y),
                  std::min(a.x, b.x), std::max(a.x, b.x), {}};
        line.increment.add(count, a.y < b.y ? -1 : 1);
        lines.push_back(std::move(line));
    }
    std::sort(lines.begin(), lines.end(), [](const Line &a, const Line &b) { return a.ymin < b.ymin; });
    const auto events = cuts(lines, budget);
    Partition area{};
    Active active;
    std::vector<Crossing> row;
    auto next = lines.begin();
    for (auto lo = events.begin(); lo != events.end() && std::next(lo) != events.end(); ++lo) {
        const auto &hi = *std::next(lo);
        const Rational y = budget.bounded((*lo + hi) / 2);
        expire(active, *lo);
        while (next != lines.end() && next->ymin <= *lo)
            active.push_back(&*next++);
        row.clear();
        for (const auto *line : active)
            row.push_back({budget.bounded(line->x(y)), line->increment});
        std::sort(row.begin(), row.end(), [](const Crossing &a, const Crossing &b) { return a.x < b.x; });

        // Width is affine throughout the slab. The midpoint rule is exact.
        // Apply coincident crossings together before classifying a face.
        Winding winding;
        for (std::size_t i = 0; i < row.size();) {
            const auto &x = row[i].x;
            do {
                winding.add(row[i++].increment, 1);
            } while (i < row.size() && row[i].x == x);
            const auto index = face(winding, clipped);
            if (index && i < row.size())
                area[index] = budget.bounded(area[index] + (row[i].x - x) * (hi - *lo));
        }
        if (winding != Winding{})
            throw std::logic_error("Unbalanced ink scanline");
    }
    return area;
}

} // namespace glyphometry::ink
