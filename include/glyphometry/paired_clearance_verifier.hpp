#pragma once

#include <glyphometry/paired_clearance.hpp>

namespace glyphometry::verification {

// Recheck the signed optimum and the inclusion of both threshold intervals
// against the supplied outlines. The reason describes a failed check.
bool verify_paired_clearance(const Outline &body, const Outline &left,
                             const Outline &right,
                             const PairedClearanceQuery &query,
                             const PairedClearanceProof &proof,
                             std::string &reason);
} // namespace glyphometry::verification
