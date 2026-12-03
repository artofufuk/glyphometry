#include "comparison_budget.hpp"
#include "bezier_split.hpp"

#include <algorithm>
#include <array>
#include <set>

namespace glyphometry::detail {
namespace {
using Box = std::array<Rational, 4>;

Box hull(const Segment &s) {
    Box box{s.front().x, s.front().y, s.front().x, s.front().y};
    for (const Point &p : s) {
        box[0] = std::min(box[0], p.x);
        box[1] = std::min(box[1], p.y);
        box[2] = std::max(box[2], p.x);
        box[3] = std::max(box[3], p.y);
    }
    return box;
}

struct Span {
    Rational left, right;
    int side, crossing;
};

// A retained hull blocks its entire x projection. To the left of that
// projection its ray contribution telescopes to the endpoint height change.
// To the right it is zero. Overlapping blockers are merged before a gap is used.
struct Strip {
    const Rational low, y, high, x_resolution;
    ComparisonBudget &budget;
    std::vector<Span> spans;

    void block(Rational x0, Rational x1, const Segment &s, int side) {
        if (spans.size() == 8192) throw SearchStop{"spatial_span_limit"};
        spans.push_back({std::move(x0), std::move(x1), side,
                         int(s.back().y > y) - int(s.front().y > y)});
    }

    void project(const Segment &s, int side, unsigned depth, unsigned limit) {
        budget.visit();
        budget.stats.spatial_depth = std::max<std::size_t>(budget.stats.spatial_depth, depth);
        const Box box = hull(s);
        if (box[3] <= low || box[1] >= high) return;
        if (s.size() == 2 && s.front().y != s.back().y) {
            // Exact clipping of a nonhorizontal line to the closed strip.
            const Point &a = s.front(), &b = s.back();
            auto x_at = [&](const Rational &height) {
                return budget.bounded(a.x + (b.x-a.x) * ((height-a.y)/(b.y-a.y)));
            };
            auto x0 = x_at(std::max(low, box[1])), x1 = x_at(std::min(high, box[3]));
            if (x1 < x0) std::swap(x0, x1);
            block(std::move(x0), std::move(x1), s, side);
            return;
        }
        if (depth == limit || box[2] - box[0] <= x_resolution ||
            (low <= box[1] && box[3] <= high)) {
            if (depth == limit) ++budget.stats.spatial_depth_limited_hulls;
            block(box[0], box[2], s, side);
            return;
        }
        auto [left, right] = halves(s);
        project(left, side, depth+1, limit);
        project(right, side, depth+1, limit);
    }

    struct SearchStop { const char *label; };

    std::optional<Result> gaps(const Outline &a, const Outline &b) {
        std::sort(spans.begin(), spans.end(), [&](const Span &a, const Span &b) {
            budget.visit();
            return a.left < b.left || (a.left == b.left && a.right < b.right);
        });
        std::array<int,2> winding{};
        std::size_t i = 0;
        while (i < spans.size()) {
            Rational end = spans[i].right;
            do {
                budget.visit();
                end = std::max(end, spans[i].right);
                winding[spans[i].side] -= spans[i].crossing;
                ++i;
            } while (i < spans.size() && spans[i].left <= end);
            if (i == spans.size()) break;
            if (budget.stats.spatial_cells == budget.limits.max_spatial_cells)
                throw SearchStop{"spatial_cell_limit"};
            ++budget.stats.spatial_cells;
            if ((winding[0] == 0) == (winding[1] == 0)) continue;
            Point center{budget.bounded((end + spans[i].left)/2), y};
            ++budget.stats.spatial_queries;
            auto found = confirm_interior(a, b, center, budget);
            if (found && *found->winding == winding) {
                found->method = "spatial_cell_witness";
                found->witness_cell = Box{end, low, spans[i].left, high};
                return found;
            }
        }
        return std::nullopt;
    }
};
} // namespace

void search_spatial(const Outline &a, const Outline &b, ComparisonBudget &budget, Result &result) {
    auto &stats = budget.stats;
    const auto &limits = budget.limits;
    auto miss = [&](const char *reason) { result.reason += std::string(";") + reason; };
    if (!limits.max_spatial_rows || !limits.max_spatial_cells) {
        miss(limits.max_spatial_rows ? "spatial_cell_limit" : "spatial_row_limit");
        return;
    }
    // Bounds for intermediate operands: at most 24 dyadic subdivisions of
    // degree <=3. Every local seed uses extrema of one original control hull.
    // The same conservative 128*b+1024 preflight as legacy winding applies.
    const unsigned depth = std::min(limits.max_spatial_depth, 24u);
    const auto divisor = 1u << depth;
    std::optional<Box> bounds;
    std::vector<Rational> local_y;
    for (const Outline *outline : {&a, &b}) {
        for (const auto &contour : outline->contours) {
            for (const auto &s : contour) {
                budget.visit();
                const Box box = hull(s);
                if (!bounds) bounds = box;
                for (int axis : {0,1}) {
                    (*bounds)[axis] = std::min((*bounds)[axis], box[axis]);
                    (*bounds)[axis+2] = std::max((*bounds)[axis+2], box[axis+2]);
                }
                local_y.push_back(budget.bounded((box[1]+box[3])/2));
            }
        }
    }
    if (!bounds || (*bounds)[1] == (*bounds)[3] || (*bounds)[0] == (*bounds)[2]) {
        miss("spatial_degenerate_box");
        return;
    }
    const Rational width = (*bounds)[2] - (*bounds)[0], height = (*bounds)[3] - (*bounds)[1];
    const Rational half_height = budget.bounded(height / (4u * divisor));
    const Rational x_resolution = budget.bounded(width / divisor);
    // Deterministic global heights in breadth-first order, interleaved with
    // candidate heights from local segment hulls. They select search regions
    // only; all winding and trace-exclusion decisions use exact arithmetic.
    auto charged_less = [&](const Rational &x, const Rational &y) { budget.visit(); return x < y; };
    std::set<Rational, decltype(charged_less)> seen(charged_less);
    std::size_t local = 0;
    auto try_row = [&](const Rational &y) -> bool {
        budget.visit();
        if (!seen.insert(y).second) return false;
        if (stats.spatial_rows == limits.max_spatial_rows)
            throw Strip::SearchStop{"spatial_row_limit"};
        ++stats.spatial_rows;
        Strip strip{budget.bounded(y-half_height), y, budget.bounded(y+half_height), x_resolution, budget, {}};
        for (int side = 0; side < 2; ++side)
            for (const auto &contour : (side ? b : a).contours)
                for (const auto &s : contour) strip.project(s, side, 0, depth);
        if (auto found = strip.gaps(a,b)) {
            found->reason = result.reason + ";spatial_trace_free_cell";
            result = std::move(*found);
            return true;
        }
        return false;
    };
    try {
        for (unsigned denominator = 2; denominator <= 32; denominator *= 2) {
            for (unsigned k = 1; k < denominator; k += 2) {
                if (try_row(budget.bounded((*bounds)[1] + height*k/denominator))) return;
                if (local < local_y.size() && try_row(local_y[local++])) return;
            }
        }
        while (local < local_y.size())
            if (try_row(local_y[local++])) return;
        miss("spatial_rows_exhausted");
    } catch (const Strip::SearchStop &stop) {
        miss(stop.label);
    }
}

} // namespace glyphometry::detail
