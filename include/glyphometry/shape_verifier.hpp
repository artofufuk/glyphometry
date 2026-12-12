#pragma once

#include <glyphometry/shape.hpp>
#include <glyphometry/verifier.hpp>

namespace glyphometry::verification {

// Both selections must be untransformed. The comparison grid is the left
// UPM and the recovered affine is applied only to the left selection.
Inputs shape_inputs(Selection left, Selection right, const Affine &transform);

// Replays the polynomial restrictions of one map, without trusting a
// shape key or repeating the search. This does not prove uniqueness.
[[nodiscard]] Verdict verify_shape(const Outline &left, const Outline &right, const ShapeMap &match,
                                   const VerifyLimits &limits = {});

} // namespace glyphometry::verification
