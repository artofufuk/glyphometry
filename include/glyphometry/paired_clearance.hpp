#pragma once

#include <glyphometry/gaps.hpp>

namespace glyphometry {

// Both rectangular marks receive the same horizontal translation in font units.
// The body is fixed. Its exposed upper cap must rise under the left mark and
// fall under the right throughout their swept horizontal spans.
struct PairedClearanceQuery {
    GapInterval shifts;
    Rational threshold;
    unsigned depth = 32; // One to 48 bisections of each search interval.
};

struct PairedClearanceProof {
    GapInterval optimum_x;   // Encloses the unique maximizing translation.
    GapInterval optimum_gap; // Encloses the maximum of the smaller signed gap.
    // At or above threshold. An absent outer certifies the empty set.
    // An absent inner makes no existence claim.
    std::optional<GapInterval> feasible_inner, feasible_outer;
    friend bool operator==(const PairedClearanceProof&, const PairedClearanceProof&) = default;
};

struct PairedClearanceResult {
    std::optional<PairedClearanceProof> proof;
    std::string reason;
};

PairedClearanceResult paired_clearance(const Outline& body, const Outline& left, const Outline& right,
                                       const PairedClearanceQuery& query);
} // namespace glyphometry
