#pragma once

#include <glyphometry/motion.hpp>
#include <glyphometry/verifier.hpp>

namespace glyphometry::verification {
// Bind the assignment, its dual and the complete set of optimal edges to
// the two raw selections in their common font coordinate system.
std::string encode_motion(const Inputs& inputs, const MotionResult& result);
}
