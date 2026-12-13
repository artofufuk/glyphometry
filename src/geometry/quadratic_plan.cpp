#include <glyphometry/quadratic_plan.hpp>
#include "comparison_limits.hpp"

#include <algorithm>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {

using detail::ComparisonBudget;
using boost::multiprecision::cpp_int;
using Ranges = std::vector<QuadraticRange>;

Rational third(const Segment &s, Rational Point::*axis) {
    return s[3].*axis - 3 * s[2].*axis + 3 * s[1].*axis - s[0].*axis;
}

// On the unit interval the residual is D t(1-t)(1-2t)/2. Its two
// opposite extrema have squared norm |D|^2/432. A convex blend cannot
// increase the maximum over masters, by the triangle inequality.
Rational peak(const Segment &s, const ComparisonBudget &budget) {
    const auto x = budget.bounded(third(s, &Point::x));
    const auto y = budget.bounded(third(s, &Point::y));
    return budget.bounded((x * x + y * y) / 432);
}

Ranges profile(std::span<const Outline> masters, std::size_t capacity, const ComparisonBudget &budget) {
    const auto &base = masters.front();
    const auto size = budget.validate_input(base);
    budget.stats.left_segments = size;
    if (size > capacity)
        throw StopReason::certificate_limit;
    Ranges ranges;
    ranges.reserve(size);
    for (std::size_t m = 0; m < masters.size(); ++m) {
        const auto &source = masters[m];
        if (m)
            budget.stats.right_segments = budget.validate_input(source);
        if (source.units_per_em != base.units_per_em)
            throw StopReason::incompatible_units;
        if (source.frame != base.frame)
            throw StopReason::incompatible_frames;
        if (source.contours.size() != base.contours.size())
            throw StopReason::incompatible_masters;
        std::size_t index = 0;
        for (std::size_t c = 0; c < source.contours.size(); ++c) {
            const auto &path = source.contours[c];
            if (path.size() != base.contours[c].size())
                throw StopReason::incompatible_masters;
            for (std::size_t i = 0; i < path.size(); ++i, ++index) {
                if (path[i].size() != base.contours[c][i].size())
                    throw StopReason::incompatible_masters;
                if (!m)
                    ranges.push_back({c, i, 0, 1, 0, 0});
                if (path[i].size() == 4) {
                    const auto error = peak(path[i], budget);
                    auto &range = ranges[index];
                    if (error > range.error2) {
                        range.error2 = error;
                        range.master = m;
                    }
                }
            }
        }
    }
    return ranges;
}

cpp_int sixth(std::size_t pieces) {
    const cpp_int cube = cpp_int(pieces) * pieces * pieces;
    return cube * cube;
}

void meet_tolerance(Ranges &ranges, std::size_t capacity, const Rational &tolerance,
                    const ComparisonBudget &budget) {
    if (detail::bit_size(tolerance) > budget.limits.max_coordinate_bits)
        throw StopReason::coordinate_bits;
    const auto target = budget.bounded(tolerance * tolerance);
    auto spare = capacity - ranges.size();
    for (auto &r : ranges) {
        budget.visit();
        if (r.error2 <= target)
            continue;
        // For a fixed source cubic, E(n) = E(1)/n^6 in squared units.
        // Keep one piece available for each unprocessed segment.
        const auto fits = [&](std::size_t n) { return r.error2 <= budget.bounded(target * sixth(n)); };
        std::size_t lo = 1, hi = 1;
        do {
            if (hi == spare + 1)
                throw StopReason::certificate_limit;
            lo = hi;
            hi += std::min(hi, spare + 1 - hi);
        } while (!fits(hi));
        while (hi - lo > 1) {
            const auto mid = std::midpoint(lo, hi);
            if (fits(mid))
                hi = mid;
            else
                lo = mid;
        }
        spare -= hi - 1;
        r.count = hi;
        r.error2 = budget.bounded(r.error2 / sixth(hi));
    }
}

void minimize_error(Ranges &ranges, std::size_t capacity, std::size_t cap, const ComparisonBudget &budget) {
    auto used = ranges.size();
    if (used > cap)
        throw StopReason::certificate_limit;
    if (used == cap)
        return;

    std::vector<Rational> initial;
    initial.reserve(used);
    std::vector<std::size_t> heap;
    heap.reserve(used);
    for (const auto &r : ranges) {
        if (r.error2 > 0)
            heap.push_back(initial.size());
        initial.push_back(r.error2);
    }
    const auto less = [&](std::size_t a, std::size_t b) {
        budget.visit();
        return ranges[a].error2 < ranges[b].error2;
    };
    std::make_heap(heap.begin(), heap.end(), less);
    while (!heap.empty() && used < cap) {
        // Every current maximizer needs one more piece to improve the
        // maximum. If the entire tie cannot fit, spend nothing on it.
        const auto &largest = ranges[heap.front()].error2;
        auto end = heap.end();
        do {
            budget.visit();
            std::pop_heap(heap.begin(), end--, less);
        } while (end != heap.begin() && ranges[heap.front()].error2 == largest);
        const auto tied = static_cast<std::size_t>(heap.end() - end);
        if (tied > cap - used)
            break;
        if (tied > capacity - used)
            throw StopReason::certificate_limit;
        used += tied;
        while (end != heap.end()) {
            auto &r = ranges[*end];
            ++r.count;
            r.error2 = budget.bounded(initial[*end] / sixth(r.count));
            std::push_heap(heap.begin(), ++end, less);
        }
    }
}

// Sample a cubic at half-piece steps. For p(k)=a k^3 + b k^2 + c k + d,
// the initial forward differences are a+b+c, 6a+2b and 6a. Exact rational
// additions avoid drift, including at the shared endpoint of two pieces.
struct Samples {
    Rational value, first, second, third_step;

    Samples(const Segment &s, Rational Point::*axis, const Rational &h, const ComparisonBudget &budget)
        : value(s.front().*axis) {
        const auto a = budget.bounded(third(s, axis) * h * h * h);
        const auto b = budget.bounded(3 * (s[2].*axis - 2 * s[1].*axis + value) * h * h);
        const auto c = budget.bounded(3 * (s[1].*axis - value) * h);
        first = budget.bounded(a + b + c);
        second = budget.bounded(6 * a + 2 * b);
        third_step = budget.bounded(6 * a);
    }

    Rational next(const ComparisonBudget &budget) {
        value = budget.bounded(value + first);
        first = budget.bounded(first + second);
        second = budget.bounded(second + third_step);
        return value;
    }
};

void append(Contour &dest, const Segment &s, std::size_t count, const ComparisonBudget &budget) {
    if (s.size() < 4) {
        dest.push_back(s);
        return;
    }
    if (count == 1) {
        const auto control = [&](Rational Point::*axis) {
            return budget.bounded((3 * (s[1].*axis + s[2].*axis) - s[0].*axis - s[3].*axis) / 4);
        };
        dest.push_back({s.front(), {control(&Point::x), control(&Point::y)}, s.back()});
        return;
    }
    const Rational step(1, cpp_int(count) * 2);
    Samples x(s, &Point::x, step, budget), y(s, &Point::y, step, budget);
    Point start = s.front();
    for (std::size_t i = 0; i < count; ++i) {
        const Point mid{x.next(budget), y.next(budget)};
        const Point end{x.next(budget), y.next(budget)};
        const Point control{budget.bounded(2 * mid.x - (start.x + end.x) / 2),
                            budget.bounded(2 * mid.y - (start.y + end.y) / 2)};
        dest.push_back({start, control, end});
        start = end;
    }
}

template <class Allocate>
QuadraticPlanResult convert(std::span<const Outline> masters, const ComparisonLimits &limits,
                            std::stop_token stop, Allocate allocate) {
    QuadraticPlanResult result;
    ComparisonBudget budget{limits, stop, result.stats};
    try {
        if (masters.empty())
            throw StopReason::incompatible_masters;
        const auto capacity = limits.max_certificate_pieces / masters.size();
        QuadraticPlan plan;
        plan.ranges = profile(masters, capacity, budget);
        allocate(plan.ranges, capacity, budget);

        std::vector<std::size_t> sizes(masters.front().contours.size());
        for (auto &r : plan.ranges) {
            r.first = sizes[r.contour];
            sizes[r.contour] += r.count;
        }
        const auto count = std::accumulate(sizes.begin(), sizes.end(), std::size_t{});
        // Capacity was divided by the master count before allocating.
        budget.visit(count * masters.size());
        plan.masters.reserve(masters.size());
        for (const auto &source : masters) {
            budget.visit();
            auto &dest = plan.masters.emplace_back();
            dest.units_per_em = source.units_per_em;
            dest.frame = source.frame;
            dest.contours.resize(sizes.size());
            for (std::size_t c = 0; c < sizes.size(); ++c)
                dest.contours[c].reserve(sizes[c]);
            for (const auto &r : plan.ranges) {
                budget.visit();
                append(dest.contours[r.contour], source.contours[r.contour][r.segment], r.count, budget);
            }
        }
        result.stats.certificate_pieces = count * masters.size();
        result.plan = std::move(plan);
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}

} // namespace

QuadraticPlanResult quadratic_plan(std::span<const Outline> masters, const Rational &tolerance,
                                   const ComparisonLimits &limits, std::stop_token stop) {
    if (tolerance <= 0)
        throw std::invalid_argument("Approximation tolerance must be positive");
    return convert(masters, limits, stop, [&](Ranges &ranges, std::size_t capacity, const ComparisonBudget &budget) {
        meet_tolerance(ranges, capacity, tolerance, budget);
    });
}

QuadraticPlanResult quadratic_plan_for_budget(std::span<const Outline> masters, std::size_t max_segments_per_master,
                                              const ComparisonLimits &limits, std::stop_token stop) {
    return convert(masters, limits, stop, [&](Ranges &ranges, std::size_t capacity, const ComparisonBudget &budget) {
        minimize_error(ranges, capacity, max_segments_per_master, budget);
    });
}

} // namespace glyphometry
