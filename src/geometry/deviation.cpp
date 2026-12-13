#include <glyphometry/deviation.hpp>
#include "deviation_curve.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {

using detail::ComparisonBudget;
using Relation = DeviationRelation;

struct Grid {
    std::vector<Rational> fixed;
    std::vector<std::vector<Rational>> knots;
    std::size_t cells = 1, vertices = 1, corners = 1;
};

Grid partition(const VariableGlyph &glyph, const DeviationOptions &options, const ComparisonBudget &budget,
               std::span<const AxisSample> additional = {}) {
    if (options.ranges.empty() || options.ranges.size() > glyph.axis_count())
        throw std::invalid_argument("Expected at least one distinct varying axis");
    if (!options.fixed.empty() && options.fixed.size() != glyph.axis_count())
        throw std::invalid_argument("Expected one fixed coordinate per variation axis");
    Grid grid;
    grid.fixed.resize(glyph.axis_count());
    std::vector<MeasureInterval> box(glyph.axis_count());
    std::vector<bool> active(glyph.axis_count());
    const auto coordinate = [&](const Rational &value) {
        const auto bits = detail::bit_size(value);
        budget.stats.max_input_bits = std::max(budget.stats.max_input_bits, bits);
        if (bits > budget.limits.max_coordinate_bits)
            throw StopReason::coordinate_bits;
    };
    for (const auto &[axis, lo, hi] : options.ranges) {
        if (axis >= active.size() || active[axis] || lo >= hi)
            throw std::invalid_argument("Invalid axis index, duplicate axis or empty range");
        coordinate(lo);
        coordinate(hi);
        active[axis] = true;
        box[axis] = {lo, hi};
        grid.fixed[axis] = lo;
    }
    if (!options.fixed.empty()) {
        for (std::size_t i = 0; i < active.size(); ++i) {
            if (active[i])
                continue;
            coordinate(options.fixed[i]);
            box[i] = {options.fixed[i], options.fixed[i]};
            grid.fixed[i] = options.fixed[i];
        }
    }
    budget.visit(glyph.evaluation_work());
    auto knots = glyph.partition(box);
    if (!additional.empty()) {
        // Deduplicate before copying coordinates into the grid. The sum
        // of interior knot counts cannot exceed the vertex product.
        std::set<std::pair<std::size_t, Rational>> unique;
        for (const auto &[axis, x] : additional) {
            budget.visit();
            coordinate(x);
            if (axis >= active.size() || !active[axis] || x < box[axis].lower || x > box[axis].upper)
                throw std::invalid_argument("Sample must lie on a varying axis inside the requested range");
            if (x != box[axis].lower && x != box[axis].upper)
                unique.emplace(axis, x);
            if (unique.size() > options.max_vertices)
                throw StopReason::work_limit;
        }
        for (const auto &[axis, x] : unique)
            knots[axis].push_back(x);
    }
    for (const auto &range : options.ranges) {
        auto &values = knots[range.axis];
        if (!additional.empty()) {
            std::sort(values.begin(), values.end());
            values.erase(std::unique(values.begin(), values.end()), values.end());
        }
        if (grid.vertices > options.max_vertices / values.size())
            throw StopReason::work_limit;
        grid.vertices *= values.size();
        grid.cells *= values.size() - 1;
        grid.corners *= 2;
        grid.knots.push_back(std::move(values));
    }
    return grid;
}

struct Weight {
    std::size_t corner;
    Rational scalar;
};

// The first range has the low corner bit. At a face of the outer box
// only corners on that face contribute. Avoid evaluating zero products.
std::vector<Weight> weights(const DeviationOptions &options, std::span<const Rational> location,
                            const ComparisonBudget &budget) {
    std::vector<Weight> blend{{0, 1}};
    std::size_t bit = 1;
    for (const auto &[axis, lo, hi] : options.ranges) {
        const auto &x = location[axis];
        if (x == hi) {
            for (auto &w : blend)
                w.corner |= bit;
        } else if (x != lo) {
            const Rational t = budget.bounded((x - lo) / (hi - lo));
            const auto n = blend.size();
            blend.reserve(n * 2);
            for (std::size_t i = 0; i < n; ++i) {
                const auto w = budget.bounded(t * blend[i].scalar);
                blend[i].scalar -= w;
                blend.push_back({blend[i].corner | bit, w});
            }
        }
        bit *= 2;
    }
    return blend;
}

struct Search {
    const VariableGlyph &glyph;
    const DeviationOptions &options;
    const ComparisonBudget &budget;
    const Rational limit;
    const OutlineSampling sampling;
    std::vector<Outline> corners{};
    InterpolationDeviation result{};

    Outline instance(std::span<const Rational> location) const {
        budget.visit(glyph.evaluation_work());
        auto outline = glyph.sample(location, sampling);
        budget.stats.left_segments = budget.validate_input(outline);
        return outline;
    }

    void load_corners(const Grid &grid) {
        auto location = grid.fixed;
        std::size_t remaining = options.max_corner_controls;
        for (std::size_t i = 0; i < grid.corners; ++i) {
            std::size_t bit = 1;
            for (const auto &[axis, lo, hi] : options.ranges) {
                location[axis] = i & bit ? hi : lo;
                bit *= 2;
            }
            auto outline = instance(location);
            for (const auto &contour : outline.contours)
                for (const auto &segment : contour) {
                    if (segment.size() > remaining)
                        throw StopReason::work_limit;
                    remaining -= segment.size();
                }
            corners.push_back(std::move(outline));
        }
    }

    void inspect(const std::vector<Rational> &location) {
        const auto blend = weights(options, location, budget);
        if (blend.size() == 1)
            return; // An outer corner has zero residual by construction.
        const auto actual = instance(location);
        for (std::size_t i = 0; i < actual.contours.size(); ++i) {
            for (std::size_t j = 0; j < actual.contours[i].size(); ++j) {
                Segment difference = actual.contours[i][j];
                for (const auto &[corner, scalar] : blend) {
                    budget.visit(difference.size());
                    const auto &reference = corners[corner].contours.at(i).at(j);
                    for (std::size_t k = 0; k < difference.size(); ++k) {
                        difference[k].x -= scalar * reference.at(k).x;
                        difference[k].y -= scalar * reference.at(k).y;
                    }
                }
                Rational bound = 0;
                for (const auto &p : difference)
                    bound = std::max(bound, budget.bounded(p.x * p.x + p.y * p.y));
                result.control_squared = std::max(result.control_squared, bound);
                if (bound <= result.peak_squared.lower)
                    continue;

                const auto peak = detail::curve_deviation(difference, limit, options.bits, budget);
                if (peak.squared.lower > result.peak_squared.lower || peak.relation > result.relation ||
                    (!result.location && peak.squared.upper > 0)) {
                    result.peak_squared.lower = peak.squared.lower;
                    result.location = DeviationLocation{location, i, j, peak.parameter};
                }
                result.peak_squared.upper = std::max(result.peak_squared.upper, peak.squared.upper);
                result.relation = std::max(result.relation, peak.relation);
            }
        }
    }

    InterpolationDeviation run(const Grid &grid) {
        result.relation = limit == 0 ? Relation::equal : Relation::below;
        result.vertices = grid.vertices;
        result.cells = grid.cells;
        // Only the exact model extends the vertex maximum to entire cells.
        // For rounded instances even an affine span may have interior jumps.
        if (grid.vertices == grid.corners) {
            (void)instance(grid.fixed);
            return result;
        }
        load_corners(grid);
        auto location = grid.fixed;
        for (std::size_t i = 0; i < grid.vertices; ++i) {
            budget.visit();
            std::size_t index = i;
            for (std::size_t j = 0; j < grid.knots.size(); ++j) {
                const auto &values = grid.knots[j];
                location[options.ranges[j].axis] = values[index % values.size()];
                index /= values.size();
            }
            inspect(location);
        }
        return result;
    }
};

DeviationResult measure_deviation(const VariableGlyph &glyph, const DeviationOptions &options,
                                  OutlineSampling sampling, std::span<const AxisSample> additional,
                                  const ComparisonLimits &limits, std::stop_token stop) {
    if (options.bits > 64 || options.threshold < 0)
        throw std::invalid_argument("Expected a nonnegative distance and 0..64 bits");
    DeviationResult result;
    const ComparisonBudget budget{limits, stop, result.stats};
    try {
        budget.visit();
        result.stats.max_input_bits = detail::bit_size(options.threshold);
        if (result.stats.max_input_bits > limits.max_coordinate_bits)
            throw StopReason::coordinate_bits;
        const auto grid = partition(glyph, options, budget, additional);
        Search search{glyph, options, budget, budget.bounded(options.threshold * options.threshold), sampling};
        auto report = search.run(grid);
        budget.visit();
        result.report = std::move(report);
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}

} // namespace

DeviationResult interpolation_deviation(const VariableGlyph &glyph, const DeviationOptions &options,
                                        const ComparisonLimits &limits, std::stop_token stop) {
    return measure_deviation(glyph, options, {OutlinePrecision::exact}, {}, limits, stop);
}

DeviationResult sampled_deviation(const VariableGlyph &glyph, const DeviationOptions &options,
                                  OutlineSampling sampling, std::span<const AxisSample> additional,
                                  const ComparisonLimits &limits, std::stop_token stop) {
    if (sampling.precision != OutlinePrecision::fixed_26_6 && sampling.precision != OutlinePrecision::binary32)
        throw std::invalid_argument("Expected 26.6 or binary32 samples");
    return measure_deviation(glyph, options, sampling, additional, limits, stop);
}

namespace {

struct GlyphKnots {
    GlyphId id;
    std::vector<Rational> knots;

    bool has_interior(const Rational &lo, const Rational &hi) const {
        const auto next = std::upper_bound(knots.begin(), knots.end(), lo);
        return next != knots.end() && *next < hi;
    }
};

struct Planner {
    const VariableFont &font;
    const DeviationOptions &options;
    const AxisPlanLimits &limits;
    const ComparisonBudget &budget;
    std::vector<GlyphKnots> entries{};
    AxisPlan plan{};

    void collect(std::span<const GlyphId> selection) {
        std::set<Rational> candidates;
        std::size_t stored = 0;
        const auto count = font.font().glyph_count();
        std::vector<bool> seen(count);
        const auto add = [&](GlyphId id) {
            if (id >= count)
                throw std::out_of_range("Glyph ID is outside the font inventory");
            if (seen[id])
                throw std::invalid_argument("Duplicate glyph ID in axis plan");
            seen[id] = true;
            budget.visit();
            const auto glyph = font.glyph(id);
            auto grid = partition(glyph, options, budget);
            // Exercise placement even if every span is knot-free.
            budget.visit(glyph.evaluation_work());
            budget.validate_input(glyph.at(grid.fixed));
            auto &knots = grid.knots.front();
            if (knots.size() > limits.max_stored_knots - stored)
                throw StopReason::work_limit;
            stored += knots.size();
            candidates.insert(knots.begin(), knots.end());
            if (candidates.size() > limits.max_candidates)
                throw StopReason::work_limit;
            if (knots.size() > 2)
                entries.push_back({id, std::move(knots)});
        };
        if (selection.empty()) {
            for (std::size_t i = 0; i < count; ++i)
                add(static_cast<GlyphId>(i));
        } else {
            for (auto id : selection)
                add(id);
        }
        plan.glyphs = selection.empty() ? count : selection.size();
        plan.candidates.assign(candidates.begin(), candidates.end());
    }

    // The first failing glyph rules out the edge for the whole selection.
    // Glyphs with no internal knot are affine throughout the span.
    std::optional<MeasureInterval> edge(std::size_t first, std::size_t last) {
        auto test = options;
        auto &range = test.ranges.front();
        range.lower = plan.candidates[first];
        range.upper = plan.candidates[last];
        MeasureInterval peak;
        for (const auto &entry : entries) {
            budget.visit();
            if (!entry.has_interior(range.lower, range.upper))
                continue;
            auto local = limits.query;
            local.max_work = std::min(local.max_work, limits.max_work - budget.stats.work);
            const auto result = interpolation_deviation(font.glyph(entry.id), test, local, budget.stop);
            budget.visit(result.stats.work);
            if (!result.report)
                throw result.stop_reason;
            if (result.report->relation == Relation::above) {
                if (plan.rejected.size() >= budget.limits.max_certificate_pieces)
                    throw StopReason::certificate_limit;
                plan.rejected.push_back({first, last, entry.id});
                return std::nullopt;
            }
            const auto &p = result.report->peak_squared;
            peak.lower = std::max(peak.lower, p.lower);
            peak.upper = std::max(peak.upper, p.upper);
        }
        return peak;
    }

    void solve() {
        const auto n = plan.candidates.size();
        std::vector<std::size_t> parent(n);
        std::vector<MeasureInterval> errors(n);
        auto &cost = plan.minimum_intervals;
        cost.resize(n);
        for (std::size_t last = 1; last < n; ++last) {
            // Consecutive knots always form an exact edge. Test only
            // shortcuts that can improve the shortest path to this knot.
            cost[last] = cost[last - 1] + 1;
            parent[last] = last - 1;
            for (std::size_t first = 0; first + 1 < last; ++first) {
                budget.visit();
                if (cost[first] + 1 >= cost[last])
                    continue;
                if (const auto peak = edge(first, last)) {
                    cost[last] = cost[first] + 1;
                    parent[last] = first;
                    errors[last] = *peak;
                }
            }
        }
        for (std::size_t i = n - 1; i; i = parent[i]) {
            plan.retained.push_back(plan.candidates[i]);
            plan.peak_squared.lower = std::max(plan.peak_squared.lower, errors[i].lower);
            plan.peak_squared.upper = std::max(plan.peak_squared.upper, errors[i].upper);
        }
        plan.retained.push_back(plan.candidates.front());
        std::reverse(plan.retained.begin(), plan.retained.end());
    }
};

} // namespace

AxisPlanResult plan_axis(const VariableFont &font, const DeviationOptions &options,
                         std::span<const GlyphId> selection, const AxisPlanLimits &limits, std::stop_token stop) {
    if (options.ranges.size() != 1 || options.bits > 64 || options.threshold < 0)
        throw std::invalid_argument("Expected one varying axis, a nonnegative distance and 0..64 bits");
    AxisPlanResult result;
    auto bounds = limits.query;
    bounds.max_work = limits.max_work;
    const ComparisonBudget budget{bounds, stop, result.stats};
    try {
        budget.visit();
        result.stats.max_input_bits = detail::bit_size(options.threshold);
        if (result.stats.max_input_bits > bounds.max_coordinate_bits)
            throw StopReason::coordinate_bits;
        Planner planner{font, options, limits, budget};
        planner.collect(selection);
        planner.solve();
        budget.visit();
        result.stats.certificate_pieces = planner.plan.rejected.size();
        result.plan = std::move(planner.plan);
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}

} // namespace glyphometry
