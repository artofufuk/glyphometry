#pragma once

#include <glyphometry/representation.hpp>
#include <span>

namespace glyphometry {

// One source segment maps to [first, first + count) in the same contour
// of every output master. Piece j covers [j/count, (j+1)/count] locally.
// The first master attaining the maximum squared error breaks ties.
struct QuadraticRange {
    std::size_t contour{}, segment{}, first{}, count{}, master{};
    Rational error2{};
};

struct QuadraticPlan {
    std::vector<Outline> masters;
    std::vector<QuadraticRange> ranges; // Source contour and segment order.
};

struct QuadraticPlanResult {
    std::optional<QuadraticPlan> plan;
    StopReason stop_reason = StopReason::none;
    WorkStats stats{};
};

// Convert matched masters with the fewest shared pieces for a positive
// tolerance in design units. Lines and quadratics pass through unchanged.
// Each cubic piece keeps its endpoints and midpoint. The error compares
// corresponding parameters and holds for all convex master blends before
// rounding. max_certificate_pieces counts output segments across masters.
[[nodiscard]] QuadraticPlanResult quadratic_plan(std::span<const Outline> masters, const Rational &tolerance,
                                                 const ComparisonLimits &limits = {}, std::stop_token stop = {});

// Minimize the largest error under a shared segment count, then use the
// fewest segments attaining that error. A cap below the input count or
// insufficient output space stops with certificate_limit and no plan.
[[nodiscard]] QuadraticPlanResult quadratic_plan_for_budget(std::span<const Outline> masters,
                                                            std::size_t max_segments_per_master,
                                                            const ComparisonLimits &limits = {},
                                                            std::stop_token stop = {});

} // namespace glyphometry
