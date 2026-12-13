#include <glyphometry/grid.h>
#include <glyphometry/truetype_plan.hpp>

#include "internal.hpp"
#include "../geometry/quadratic_contour.hpp"
#include "../support/comparison_limits.hpp"

#include <algorithm>
#include <span>
#include <string>
#include <vector>

namespace {
using namespace glyphometry;
using binding::invoke;

int32_t coordinate(const Rational &value) {
    if (value < INT32_MIN || value > INT32_MAX || denominator(value) != 1)
        throw std::range_error("stored grid coordinate outside signed 32-bit integers");
    return value.convert_to<int32_t>();
}

const char *diagnostic(StopReason reason) {
    switch (reason) {
    case StopReason::invalid_outline: return "invalid outline for grid planning";
    case StopReason::incompatible_units: return "grid masters use different units per em";
    case StopReason::incompatible_frames: return "grid masters use different coordinate frames";
    case StopReason::incompatible_masters: return "grid masters have incompatible contours, segments or degrees";
    case StopReason::contour_limit: return "grid contour limit exceeded";
    case StopReason::segment_limit: return "grid segment limit exceeded";
    case StopReason::certificate_limit: return "grid piece limit exceeded across masters";
    case StopReason::coordinate_bits: return "grid coordinate or tolerance precision limit exceeded";
    case StopReason::intermediate_bits: return "grid arithmetic precision limit exceeded";
    case StopReason::work_limit: return "grid work limit exceeded";
    default: return "grid planning stopped";
    }
}

std::vector<Outline> collect(const gm_outline_t *const *masters, size_t count, const ComparisonLimits &limits) {
    if (!masters || !count || count > 256)
        throw std::invalid_argument("expected 1 to 256 grid masters");

    // Reject oversized batches before copying any outlines. A shared
    // partition always contains at least one piece per source segment.
    WorkStats stats;
    const detail::ComparisonBudget budget{limits, {}, stats};
    auto remaining = limits.max_certificate_pieces;
    for (size_t i = 0; i < count; ++i) {
        if (!masters[i] || masters[i]->open_contour)
            throw std::invalid_argument("expected a closed outline in every grid master");
        const auto n = budget.validate_input(masters[i]->outline);
        if (n > remaining)
            throw StopReason::certificate_limit;
        remaining -= n;
    }

    std::vector<Outline> originals;
    originals.reserve(count);
    for (size_t i = 0; i < count; ++i)
        originals.push_back(masters[i]->outline);
    return originals;
}
} // namespace

struct gm_grid {
    unsigned units_per_em;
    std::string frame;
    size_t implied;
    std::vector<size_t> offsets{0};
    std::vector<std::vector<gm_grid_point_t>> masters;

    gm_grid(const glyphometry::Outline &source, const glyphometry::TrueTypePlan &plan)
        : units_per_em(source.units_per_em), frame(source.frame), implied(plan.implied_points) {
        // The common mask gives identical contour offsets for every master.
        for (const auto &contour : plan.masters.front())
            offsets.push_back(offsets.back() + contour.size());
        masters.reserve(plan.masters.size());
        for (const auto &master : plan.masters) {
            auto &row = masters.emplace_back();
            row.reserve(plan.stored_points);
            for (const auto &contour : master)
                for (const auto &p : contour)
                    row.push_back({coordinate(p.point.x), coordinate(p.point.y), p.on_curve ? 1u : 0u});
        }
    }

    std::span<const gm_grid_point_t> points(size_t master, size_t contour) const {
        if (master >= masters.size())
            throw std::out_of_range("grid master index out of range");
        if (contour >= offsets.size() - 1)
            throw std::out_of_range("grid contour index out of range");
        return std::span(masters[master]).subspan(offsets[contour], offsets[contour + 1] - offsets[contour]);
    }
};

namespace {
const gm_grid &checked(const gm_grid_t *grid) {
    if (!grid)
        throw std::invalid_argument("null grid");
    return *grid;
}
} // namespace

extern "C" {

gm_grid_t *gm_grid_plan(const gm_outline_t *const *masters, size_t count,
                        double curve_tolerance, double grid_tolerance) {
    return invoke<gm_grid_t *>([&] {
        if (!std::isfinite(curve_tolerance) || curve_tolerance <= 0)
            throw std::invalid_argument("expected a finite positive curve tolerance");
        if (!std::isfinite(grid_tolerance) || grid_tolerance < 0)
            throw std::invalid_argument("expected a finite nonnegative grid tolerance");
        try {
            // Include every finite binary64 coordinate, including subnormals.
            const ComparisonLimits limits{.max_coordinate_bits = 2048};
            const auto source = collect(masters, count, limits);
            const auto curves = quadratic_plan(source, Rational(curve_tolerance), limits);
            if (!curves.plan)
                throw curves.stop_reason;
            const auto grid = truetype_plan(source, *curves.plan, Rational(grid_tolerance), limits);
            if (grid.infeasible_contour)
                throw std::domain_error("no common grid assignment for contour " +
                                        std::to_string(*grid.infeasible_contour));
            if (!grid.plan)
                throw grid.stop_reason;
            return new gm_grid(source.front(), *grid.plan);
        } catch (StopReason reason) {
            throw std::runtime_error(diagnostic(reason));
        }
    });
}

void gm_grid_free(gm_grid_t *grid) {
    delete grid;
}

size_t gm_grid_stored(const gm_grid_t *grid) {
    return invoke<size_t>([&] { return checked(grid).offsets.back(); });
}

size_t gm_grid_implied(const gm_grid_t *grid) {
    return invoke<size_t>([&] { return checked(grid).implied; });
}

size_t gm_grid_count(const gm_grid_t *grid, size_t contour) {
    return invoke<size_t>([&] { return checked(grid).points(0, contour).size(); });
}

int gm_grid_read(const gm_grid_t *grid, size_t master, size_t contour,
                 gm_grid_point_t *out, size_t capacity) {
    return invoke<int>([&] {
        const auto points = checked(grid).points(master, contour);
        if (!out || capacity < points.size())
            throw std::invalid_argument("grid output buffer missing or too small");
        std::copy(points.begin(), points.end(), out);
        return 1;
    });
}

gm_outline_t *gm_grid_outline(const gm_grid_t *grid, size_t master) {
    return invoke<gm_outline_t *>([&] {
        const auto &plan = checked(grid);
        if (master >= plan.masters.size())
            throw std::out_of_range("grid master index out of range");
        Outline result;
        result.units_per_em = plan.units_per_em;
        result.frame = plan.frame;
        result.contours.reserve(plan.offsets.size() - 1);
        for (size_t i = 0; i + 1 < plan.offsets.size(); ++i) {
            const auto points = plan.points(master, i);
            const auto position = [&](size_t j) { return Point{points[j].x, points[j].y}; };
            const auto on = [&](size_t j) { return points[j].on_curve != 0; };
            auto contour = detail::quadratic_contour(points.size(), position, on, true);
            // A single stored on-curve index denotes an isolated point
            // in a font. In this plan its source is a closed one-line path.
            if (points.size() == 1 && on(0))
                contour.push_back({position(0), position(0)});
            result.contours.push_back(std::move(contour));
        }
        return new gm_outline(std::move(result));
    });
}

} // extern "C"
