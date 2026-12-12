#pragma once

#include <glyphometry/area.hpp>
#include <glyphometry/verifier.hpp>

namespace glyphometry::verification {

// Prove the polynomial identity for every contour and the signed sum.
// Checks the model itself, independently of any particular level query.
[[nodiscard]] Verdict verify_area_model(AreaCell cell, const AreaModel &model,
                                        const ComparisonLimits &limits = {}, std::stop_token stop = {});

} // namespace glyphometry::verification
