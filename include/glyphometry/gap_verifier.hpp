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
// Replays the scalar and the complete x-location union against the bound
// snapshots. Curved locations enclose every minimizer of the signed gap.
std::string encode_clearance_location(const Inputs &inputs,
                                      const ClearanceLocationCertificate &certificate);

struct VerifiedClearance {
  Outline body, mark; // Effective coordinates in the verified comparison frame.
  GapInterval signed_bounds;
  std::vector<GapInterval> possible_x; // Closed intervals in the same units.
};

struct ClearanceReplay {
  std::optional<VerifiedClearance> measurement;
  std::string reason;
};

// The measurement is present only after the input binding, signed bounds and
// complete minimizer cover of a clearance-location-v1 packet pass replay.
ClearanceReplay verify_clearance_location(std::string_view inputs_json,
                                         std::string_view evidence_json,
                                         const VerifyLimits &limits = {});
} // namespace glyphometry::verification
