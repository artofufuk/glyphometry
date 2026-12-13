#pragma once

#include <glyphometry/glyph_math.hpp>
#include <glyphometry/quadratic_plan.hpp>

namespace glyphometry {

struct TrueTypePlan {
    // Indexed by master, contour and stored point. All masters have the
    // same on-curve flags. A contour may start between two controls.
    std::vector<std::vector<std::vector<OutlinePoint>>> masters;
    std::size_t stored_points{}, implied_points{}; // Per master.
};

struct TrueTypePlanResult {
    std::optional<TrueTypePlan> plan;
    // Present only when no common choice fits the fixed partition.
    std::optional<std::size_t> infeasible_contour;
    StopReason stop_reason = StopReason::none;
    WorkStats stats{};
};

// Minimize stored points on a fixed quadratic plan. Snap each control
// to the nearest design unit (ties toward +infinity). At every join of
// two quadratics, either store the snapped node or imply the midpoint
// between the snapped handles. Test the same-parameter error against
// each original segment over its entire interval. Zero tolerance is valid.
// Produces mathematical point lists, without checking binary field widths.
[[nodiscard]] TrueTypePlanResult truetype_plan(std::span<const Outline> originals, const QuadraticPlan &candidate,
                                               const Rational &tolerance, const ComparisonLimits &limits = {},
                                               std::stop_token stop = {});

} // namespace glyphometry
