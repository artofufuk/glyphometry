#pragma once

#include <glyphometry/measure.hpp>
#include <glyphometry/representation.hpp>

namespace glyphometry {

// Corresponding controls interpolate bilinearly over [0,1] x [0,1].
// The first corner index is u, the second is v.
struct AreaCell {
    const Outline &p00, &p10, &p01, &p11;
};

enum class AreaRelation { below, touches_from_below, equal, crosses, touches_from_above, above };

struct AreaLocation {
    MeasureInterval u, v;
};

struct AreaExtrema {
    MeasureInterval minimum, maximum;
};

struct AreaLevel {
    AreaRelation relation;
    // If present, this closed box contains at least one point at the level.
    // The relation describes the entire cell, even after refinement.
    std::optional<AreaLocation> location;
};

struct AreaSurface {
    // Tensor Bernstein coefficients of degree (2,2), indexed [u][v].
    std::array<std::array<Rational, 3>, 3> coefficients{};

    [[nodiscard]] Rational at(const Rational &u, const Rational &v) const;
    [[nodiscard]] AreaRelation classify(const Rational &level = 0) const;
    // Each interval has width at most the initial coefficient span
    // times 2^(-bits). Boundary extrema are exact. Accepts 0..64 bits.
    [[nodiscard]] AreaExtrema extrema(unsigned bits = 24) const;
    // Bisect each axis bits times (0..64). Never returns a box for a miss.
    [[nodiscard]] AreaLevel locate(const Rational &level = 0, unsigned bits = 24) const;
};

struct AreaModel {
    std::vector<AreaSurface> contours;
    AreaSurface total; // Signed sum. Overlaps count with winding multiplicity.
};

struct AreaResult {
    std::optional<AreaModel> model;
    StopReason stop_reason = StopReason::none;
    WorkStats stats{};
};

// Four closed outlines in the same frame, units and point correspondence.
// An empty outline has zero total. A stopped call has no partial model.
[[nodiscard]] AreaResult area_model(AreaCell cell, const ComparisonLimits &limits = {}, std::stop_token stop = {});

} // namespace glyphometry
