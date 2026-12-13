#pragma once

#include <glyphometry/representation.hpp>

#include <optional>
#include <span>
#include <vector>

namespace glyphometry {

struct UnsubdivideResult {
    std::vector<Outline> masters;
    std::optional<Rational> parameter;
    StopReason stop_reason = StopReason::none;
    WorkStats stats{};
};

// Remove the start knot of segment seam in each corresponding contour.
// A successful split of the new parent at parameter reproduces both input
// pieces exactly, after elevating the lower degree if needed. For seam zero
// the parent ends the contour, which starts at the former second node.
// An absent parameter with stop_reason == none means no common rational
// split exists. Failure never returns a partial edit.
[[nodiscard]] UnsubdivideResult unsubdivide(std::span<const Outline> masters, std::size_t contour, std::size_t seam,
                                            const ComparisonLimits &limits = {}, std::stop_token stop = {});

} // namespace glyphometry
