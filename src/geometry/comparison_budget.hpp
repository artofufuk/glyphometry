#pragma once

#include "comparison_limits.hpp"

namespace glyphometry::detail {

// The segments share an endpoint. The parent keeps a's stored degree.
std::optional<Segment> join_polynomial(const Segment& a, const Segment& b, ComparisonBudget& cost);
std::optional<Segment> join_polynomial(const Segment& a, const Segment& b, ComparisonBudget& cost,
                                       Rational* parameter);

std::optional<RepresentationProof> find_representation(const Outline& a, const Outline& b,
                                                       ComparisonBudget& cost);
std::optional<Result> confirm_interior(const Outline& a, const Outline& b, const Point& point,
                                       const ComparisonBudget& cost);
void search_spatial(const Outline& a, const Outline& b, ComparisonBudget& cost, Result& result);

inline void record_stop(RepresentationResult& result, StopReason reason) {
    result.stop_reason = reason;
    if (reason == StopReason::invalid_outline)
        result.input_status = InputStatus::invalid;
    if (reason == StopReason::incompatible_frames || reason == StopReason::incompatible_units)
        result.input_status = InputStatus::unsupported;
}
} // namespace glyphometry::detail
