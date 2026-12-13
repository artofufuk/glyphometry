#pragma once

#include <glyphometry/variable.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <stop_token>
#include <vector>

namespace glyphometry {

enum class JoinDecision { inconclusive, mergeable, not_subdivision, parameter_mismatch };

struct VariationJoin {
    JoinDecision decision{JoinDecision::inconclusive};
    // One cut on success. A constant pair everywhere uses 1/2.
    std::optional<Rational> parameter;
    // First incompatible location, and for a mismatch the earlier
    // nonconstant location that required a different cut.
    std::vector<Rational> witness, reference;
    // Grid size and number of visited vertices. Both are zero on stop.
    std::size_t vertices{}, checked{};
    StopReason stop_reason{StopReason::none};
    WorkStats stats{};
};

// Certify whether the seam before segment `seam` (cyclically) in `contour` is
// an exact rational subdivision with one shared parameter across every point of
// the normalized post-avar `box` in fvar axis order. Throws std::invalid_argument
// on malformed box dimensions/ranges and Unsupported on an active one-sided
// discontinuity, per VariableGlyph::partition. Invalid contour/seam selectors
// return inconclusive with StopReason::invalid_outline. Any stop returns
// inconclusive without a partial proof.
[[nodiscard]] VariationJoin variation_join(const VariableGlyph &glyph, std::span<const MeasureInterval> box,
                                           std::size_t contour, std::size_t seam, std::size_t max_vertices = 4096,
                                           const ComparisonLimits &limits = {}, std::stop_token stop = {});

} // namespace glyphometry
