#pragma once

#include <glyphometry/verifier.hpp>

namespace glyphometry::verification {
// Encodes a proposed regularized nonzero polygon-fill equality. Acceptance
// requires separate verify_serialized replay on the expected input snapshot.
std::string encode_polygon_equality(const Inputs &inputs);
} // namespace glyphometry::verification
