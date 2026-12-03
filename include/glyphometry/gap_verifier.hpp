#pragma once
#include <glyphometry/gaps.hpp>
#include <glyphometry/verifier.hpp>

namespace glyphometry::verification {
// Produce versioned, snapshot-bound evidence for verify_serialized or the
// verifier CLI. Callers measure prepare(inputs) and keep its order: body first,
// mark second.
std::string encode_raw_distance(const Inputs &inputs,
                                const RawDistanceCertificate &certificate);
// The polygon certificate encodes an exact scalar. A chord-envelope certificate
// encodes its closed common x interval, signed bounds and complete pair trees.
std::string encode_vertical_gap(const Inputs &inputs,
                                const VerticalGapCertificate &certificate);
} // namespace glyphometry::verification
