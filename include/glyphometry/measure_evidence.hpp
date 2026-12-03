#pragma once
#include <glyphometry/measure.hpp>
#include <glyphometry/verifier.hpp>

namespace glyphometry::verification {
// Link glyphometry::verifier for the optional evidence codec.
std::string encode_measure(const Inputs &inputs, const MeasureCertificate &certificate);
} // namespace glyphometry::verification
