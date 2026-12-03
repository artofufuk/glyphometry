#pragma once

#include <glyphometry/geometry.hpp>
#include <stop_token>

namespace glyphometry {

enum class MotionStatus { certified, incompatible, unsupported, budget_exhausted, cancelled, invalid_input };

struct MotionLimits {
    std::size_t max_contours = 128;  // Per outline; implementation ceiling 128.
    std::size_t max_segments = 32768; // Combined; implementation ceiling 65536.
    std::size_t max_work = 2000000;  // Logical operations, including exact comparisons.
    unsigned max_coordinate_bits = 256; // Numerator and denominator, ceiling 512 bits.
};

struct MotionEdge {
    std::size_t before{}, after{};
    Point delta;
};

struct MotionResult {
    MotionStatus status = MotionStatus::invalid_input;
    std::string reason;
    std::size_t work{};
    Rational minimum_cost{};
    std::vector<std::size_t> assignment; // One optimal after index per before contour.
    std::vector<Rational> row_dual, column_dual;
    std::vector<MotionEdge> optimal_edges; // Sorted union across all optimal assignments.
};

// Minimize the unweighted sum of squared contour translations in squared font units.
// An edge requires exact equality of directed control records after translation and
// cyclic start selection. Reversal and subdivision are outside this model.
// A contour's anchor is its lexicographically least control point.
// The common denominator of all anchor coordinates is capped at 8192 bits.
// Only a certified result carries a cost, matching and duals with evidentiary meaning.
MotionResult minimum_contour_motion(const Outline& before, const Outline& after,
                                    const MotionLimits& limits = {}, std::stop_token cancel = {});
const char* motion_status_name(MotionStatus);

} // namespace glyphometry
