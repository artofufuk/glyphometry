#pragma once

#include <glyphometry/measure.hpp>
#include <glyphometry/representation.hpp>

namespace glyphometry {

// Exact offset + sqrt(radicand), or offset - sqrt(radicand) for a
// negative root. The radicand must be nonnegative.
struct SupportValue {
    Rational offset{}, radicand{};
    bool negative_root = false;

    // Return -1, 0 or 1 for less, equal or greater, without rounding.
    [[nodiscard]] int compare(const Rational &level) const;
    [[nodiscard]] int compare(const SupportValue &other) const;
    // Rational values are exact. Otherwise width <= 2^(-bits), 0..64.
    [[nodiscard]] MeasureInterval bounds(unsigned bits = 24) const;
};

struct SupportHit {
    std::size_t contour{}, segment{};
    SupportValue parameter;
    bool whole_segment = false; // Constant projection, parameter set to zero.
};

struct SupportExtreme {
    SupportValue value;
    // Every tie in traversal order. A shared node belongs to the segment
    // starting there. A flat segment contributes one record.
    std::vector<SupportHit> locations;
};

struct DirectionalSupport {
    SupportExtreme minimum, maximum;

    [[nodiscard]] int compare_width(const Rational &level) const;
    [[nodiscard]] MeasureInterval width(unsigned bits = 24) const;
};

struct SupportResult {
    std::optional<DirectionalSupport> range;
    StopReason stop_reason = StopReason::none;
    WorkStats stats{};
};

// Exact range of direction.x * x + direction.y * y on the raw trace of a
// closed outline. Direction must be nonzero and is used without normalization.
// Empty outlines have no range. A stopped call has no partial result.
[[nodiscard]] SupportResult directional_support(const Outline &outline, const Point &direction,
                                                const ComparisonLimits &limits = {}, std::stop_token stop = {});

} // namespace glyphometry
