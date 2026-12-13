#include <glyphometry/deviation.hpp>
#include "deviation_curve.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <utility>

namespace glyphometry {
namespace {

using detail::ComparisonBudget;
using Integer = std::int64_t;
using Relation = DeviationRelation;
using boost::multiprecision::cpp_int;
#if defined(__SIZEOF_INT128__)
using Wide = __uint128_t;
#else
using Wide = boost::multiprecision::uint128_t;
#endif

cpp_int widen(Wide value) {
    return (cpp_int(static_cast<std::uint64_t>(value >> 64)) << 64) + static_cast<std::uint64_t>(value);
}

Wide squared(FixedPoint v) {
    const auto x = static_cast<Wide>(v.x < 0 ? -v.x : v.x);
    const auto y = static_cast<Wide>(v.y < 0 ? -v.y : v.y);
    return x * x + y * y;
}

FixedPoint twice(FixedPoint p) { return {2 * p.x, 2 * p.y}; }
FixedPoint sum(FixedPoint a, FixedPoint b) { return {a.x + b.x, a.y + b.y}; }

// Store endpoints as pairs of indices. This doubles explicit positions
// and keeps midpoints of adjacent off-curve controls exact.
struct End {
    unsigned a, b;

    FixedPoint at(std::span<const FixedPoint> values) const { return sum(values[a], values[b]); }
};

struct Edge {
    std::size_t contour, segment;
    End start, end;
    std::optional<unsigned> control;
};

std::vector<Edge> topology(const FixedGlyph &glyph, const ComparisonBudget &budget) {
    if (glyph.ends().size() > budget.limits.max_contours)
        throw StopReason::contour_limit;
    std::vector<Edge> edges;
    const auto flags = glyph.flags();
    std::size_t contour = 0;
    unsigned first = 0;
    for (auto last : glyph.ends()) {
        const bool on = (flags[first] & 1) != 0;
        const End initial = on ? End{first, first} : (flags[last] & 1) ? End{last, last} : End{last, first};
        End current = initial;
        std::optional<unsigned> pending;
        std::size_t segment = 0;
        const auto add = [&](End next) {
            if (edges.size() == budget.limits.max_segments)
                throw StopReason::segment_limit;
            edges.push_back({contour, segment++, current, next, pending});
            current = next;
            pending.reset();
        };
        for (unsigned i = first + (on ? 1u : 0u); i <= last; ++i) {
            if (flags[i] & 1) {
                add({i, i});
            } else {
                if (pending)
                    add({*pending, i});
                pending = i;
            }
        }
        if (pending || (on && first < last))
            add(initial);
        if (segment)
            ++contour;
        first = last + 1;
    }
    budget.stats.left_segments = edges.size();
    return edges;
}

// A quadratic lies in its control hull. After midpoint subdivision the
// integer controls have a common factor of four relative to the parent.
// Reject only if both children are bounded by an attained value. Surviving
// curves go to the exact critical-point test, even at the depth limit.
bool competitive(FixedPoint a, FixedPoint b, FixedPoint c, Wide limit, unsigned depth,
                 const ComparisonBudget &budget) {
    if (squared(b) <= limit && squared(a) <= limit && squared(c) <= limit)
        return false;
    if (!depth)
        return true;
    budget.visit();
    const auto ab = sum(a, b), bc = sum(b, c), mid = sum(ab, bc);
    if (squared(mid) > limit * 16)
        return true;
    return competitive(twice(twice(a)), twice(ab), mid, limit * 16, depth - 1, budget) ||
           competitive(mid, twice(bc), twice(twice(c)), limit * 16, depth - 1, budget);
}

struct Witness {
    int tick{};
    std::size_t contour{}, segment{};
    int half_steps{};
};

struct Search {
    const FixedGlyph &glyph;
    const LatticeOptions &query;
    const ComparisonBudget &budget;
    std::vector<std::int16_t> ticks;
    std::vector<Edge> edges;
    std::vector<FixedPoint> start, finish, residual;
    Integer count, denominator;
    Rational threshold;
    Wide control{}, lower{};
    Witness best{};
    InterpolationDeviation report{};

    Search(const FixedGlyph &g, const LatticeOptions &q, const ComparisonBudget &b)
        : glyph(g), query(q), budget(b), ticks(q.fixed), edges(topology(g, b)), start(g.point_count()),
          finish(start.size()), residual(start.size()), count(q.last - q.first), denominator(2 * count * g.scale()),
          threshold(b.bounded(q.threshold * q.threshold)) {
        ticks.resize(g.axis_count());
    }

    void evaluate(int tick, std::span<FixedPoint> out) {
        budget.visit(glyph.evaluation_work());
        ticks[query.axis] = static_cast<std::int16_t>(tick);
        glyph.evaluate(ticks, out);
        // |coordinate| < 2^30, span <= 2^15. A doubled residual is
        // < 2^47. Six subdivision levels need at most 59 magnitude
        // bits and a squared length fits in 119 bits.
        constexpr Integer bound = Integer{1} << 30;
        Integer largest = 0;
        for (const auto &p : out)
            largest = std::max({largest, std::abs(p.x), std::abs(p.y)});
        if (largest >= bound)
            throw Unsupported("Lattice coordinate exceeds the integer search range");
        // Count the unreduced common grid, including any implied midpoint.
        const auto bits = std::bit_width(static_cast<std::uint64_t>(2 * largest));
        budget.stats.max_input_bits = std::max<std::size_t>(budget.stats.max_input_bits, bits);
        if (budget.stats.max_input_bits > budget.limits.max_coordinate_bits)
            throw StopReason::coordinate_bits;
    }

    std::vector<Rational> location(int tick) const {
        std::vector<Rational> values;
        for (std::size_t i = 0; i < ticks.size(); ++i)
            values.emplace_back(i == query.axis ? tick : ticks[i], 16384);
        return values;
    }

    void observe(Wide value, int tick, const Edge &edge, int half_steps) {
        if (value > lower) {
            lower = value;
            best = {tick, edge.contour, edge.segment, half_steps};
        }
    }

    void probe(int tick, const Edge &edge, FixedPoint a, FixedPoint c) {
        const auto left = squared(a), right = squared(c);
        control = std::max({control, left, right});
        observe(16 * left, tick, edge, 0);
        observe(16 * right, tick, edge, 2);
        if (edge.control) {
            const auto b = twice(residual[*edge.control]);
            control = std::max(control, squared(b));
            observe(squared(sum(sum(a, c), twice(b))), tick, edge, 1);
        }
    }

    void refine(int tick, const Edge &edge, FixedPoint a, FixedPoint c) {
        const auto b = twice(residual[*edge.control]);
        // The initial endpoints have already contributed to lower.
        if (16 * squared(b) <= lower ||
            !competitive(twice(twice(a)), twice(twice(b)), twice(twice(c)), lower, 5, budget))
            return;
        const auto point = [&](FixedPoint p) -> Point {
            return {Rational(p.x, denominator), Rational(p.y, denominator)};
        };
        const auto peak = detail::curve_deviation({point(a), point(b), point(c)}, threshold, query.bits, budget);
        if (peak.squared.lower > report.peak_squared.lower || peak.relation > report.relation) {
            report.peak_squared.lower = peak.squared.lower;
            report.location = DeviationLocation{location(tick), edge.contour, edge.segment, peak.parameter};
        }
        report.peak_squared.upper = std::max(report.peak_squared.upper, peak.squared.upper);
        report.relation = std::max(report.relation, peak.relation);
    }

    void scan(bool refine_curves) {
        for (int tick = query.first + 1; tick < query.last; ++tick) {
            budget.visit(edges.size() + residual.size());
            evaluate(tick, residual);
            const Integer k = tick - query.first;
            for (std::size_t i = 0; i < residual.size(); ++i) {
                auto &p = residual[i];
                const auto a = start[i], c = finish[i];
                p = {count * p.x - (count - k) * a.x - k * c.x, count * p.y - (count - k) * a.y - k * c.y};
            }
            for (const auto &edge : edges) {
                if (!refine_curves)
                    probe(tick, edge, edge.start.at(residual), edge.end.at(residual));
                else if (edge.control)
                    refine(tick, edge, edge.start.at(residual), edge.end.at(residual));
            }
        }
    }

    InterpolationDeviation run() {
        evaluate(query.first, start);
        evaluate(query.last, finish);
        report.cells = static_cast<std::size_t>(count);
        report.vertices = report.cells + 1;
        scan(false);
        const cpp_int square = cpp_int(denominator) * denominator;
        report.control_squared = budget.bounded(Rational(widen(control), square));
        const auto attained = budget.bounded(Rational(widen(lower), 16 * square));
        report.peak_squared = {attained, attained};
        report.relation = attained < threshold ? Relation::below : attained > threshold ? Relation::above : Relation::equal;
        if (lower) {
            const Rational t(best.half_steps, 2);
            report.location = DeviationLocation{location(best.tick), best.contour, best.segment, {t, t}};
        }
        if (16 * control > lower)
            scan(true);
        return std::move(report);
    }
};

} // namespace

DeviationResult lattice_deviation(const FixedGlyph &glyph, const LatticeOptions &options,
                                   const ComparisonLimits &limits, std::stop_token stop) {
    if (options.axis >= glyph.axis_count() || options.first >= options.last || options.bits > 64 ||
        options.threshold < 0 || (!options.fixed.empty() && options.fixed.size() != glyph.axis_count()))
        throw std::invalid_argument("Invalid lattice interval, fixed coordinates, threshold or precision");
    DeviationResult result;
    const ComparisonBudget budget{limits, stop, result.stats};
    try {
        budget.visit(glyph.point_count());
        result.stats.max_input_bits = std::max<std::size_t>(
            {detail::bit_size(options.threshold), 15, static_cast<std::size_t>(std::bit_width(2 * glyph.scale()))});
        if (result.stats.max_input_bits > limits.max_coordinate_bits)
            throw StopReason::coordinate_bits;
        auto report = Search(glyph, options, budget).run();
        budget.visit();
        result.report = std::move(report);
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}

} // namespace glyphometry
