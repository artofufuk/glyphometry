#pragma once

#include <glyphometry/verifier.hpp>
#include <stdexcept>

namespace glyphometry {

class MotionWeightsUnavailable : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// Exact optimal assignments for lambda * sum(dx^2) + sum(dy^2), lambda >= 0.
// Returns a contour-motion-sensitivity-v1 certificate for the raw selections.
// At most six contours per side, 64 segments per contour, 256 combined.
// Coordinates must lie on the 1/65536 grid in [-2^40, 2^40] font units.
std::string contour_motion_weights_certificate(const verification::Inputs& inputs);

}
