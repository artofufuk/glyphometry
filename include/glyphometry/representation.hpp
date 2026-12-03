#pragma once

#include <glyphometry/geometry.hpp>
#include <chrono>
#include <cstddef>
#include <stop_token>

namespace glyphometry {

struct PieceInterval {
    std::size_t segment{};
    Rational begin{}, end{};
};
struct PieceMatch { PieceInterval left, right; };
struct ContourMatch {
    std::size_t left{}, right{};
    std::vector<PieceMatch> pieces;
};
struct RepresentationProof {
    bool reversed{};
    std::vector<ContourMatch> contours;
};

struct ComparisonLimits {
    std::size_t max_contours = 4096;             // Per input
    std::size_t max_segments = 32768;            // Per input
    std::size_t max_search_segments = 256;       // Per input, legacy fill search
    std::size_t max_coordinate_bits = 512;       // Each numerator and denominator
    std::size_t max_intermediate_bits = 131072;
    std::size_t max_work = 2000000;              // Representation validation, search and legacy visits
    std::size_t max_certificate_pieces = 65536;
    bool enable_spatial_witness = true;
    std::size_t max_spatial_cells = 256;         // Trace-free gap cells examined
    unsigned max_spatial_depth = 16;             // Dyadic hull refinement, hard ceiling 24
    std::size_t max_spatial_rows = 31;           // Distinct horizontal strips
    std::chrono::milliseconds wall_time{0};      // Positive enables a cooperative deadline
};
struct RepresentationResult {
    InputStatus input_status = InputStatus::unchecked;
    Proposition proposition = Proposition::regularized_nonzero_fill_equality;
    Decision decision = Decision::inconclusive;
    ProofKind proof_kind = ProofKind::none;
    VerificationStatus verification = VerificationStatus::not_run;
    StopReason stop_reason = StopReason::none;
    WorkStats stats;
    std::optional<RepresentationProof> proof;
};

// Inputs are immutable for the duration of each synchronous call.
RepresentationResult compare_representation(const Outline& left, const Outline& right,
                                            const ComparisonLimits& limits = {},
                                            std::stop_token stop = {});

struct RegionResult : RepresentationResult {
    Result detail;  // Legacy labels, exact witness, winding and optional translation.
};
RegionResult compare_region(const Outline& left, const Outline& right,
                            const ComparisonLimits& limits = {},
                            std::stop_token stop = {},
                            const std::vector<Point>& witnesses = {});

} // namespace glyphometry
