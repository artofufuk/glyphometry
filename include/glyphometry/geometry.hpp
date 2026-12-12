#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>
#include <boost/multiprecision/cpp_int.hpp>

namespace glyphometry {
using Rational = boost::multiprecision::cpp_rational;

struct Point {
    Rational x{}, y{};
    friend bool operator==(const Point&, const Point&) = default;
    friend bool operator<(const Point& a, const Point& b) {
        return a.x < b.x || (a.x == b.x && a.y < b.y);
    }
};

using Segment = std::vector<Point>;
using Contour = std::vector<Segment>;

struct Outline {
    unsigned units_per_em = 1000;
    std::string frame = "glyph-origin-x-right-y-up";
    std::vector<Contour> contours;
};

enum class Decision { proved_equal, proved_different, inconclusive };
enum class InputStatus { supported, invalid, unsupported, unchecked };
enum class VerificationStatus { not_run, verified, rejected };
enum class Proposition { regularized_nonzero_fill_equality };
enum class ProofKind { none, representation, primitive_chain, polygon_slabs, interior_witness };
enum class StopReason {
    none, invalid_outline, incompatible_units, incompatible_frames,
    contour_limit, segment_limit, coordinate_bits, intermediate_bits,
    work_limit, certificate_limit, cancelled, unresolved_representation,
    unresolved_curves, polygon_pair_limit, polygon_slab_limit, witness_limit, time_limit,
    incompatible_masters
};

struct WorkStats {
    std::size_t left_segments{}, right_segments{}, work{}, certificate_pieces{}, max_input_bits{};
    std::size_t spatial_rows{}, spatial_cells{}, spatial_queries{}, spatial_work{}, spatial_depth{};
    std::size_t spatial_depth_limited_hulls{};
};

struct Result {
    std::string decision;
    std::string method;
    std::string reason;
    std::optional<Point> witness;
    std::optional<std::array<int, 2>> winding;
    std::optional<Point> translation;
    Decision outcome = Decision::inconclusive;
    ProofKind proof_kind = ProofKind::none;
    StopReason stop_reason = StopReason::none;
    std::optional<std::array<Rational, 4>> witness_cell{}; // xmin, ymin, xmax, ymax; open interior
    std::optional<WorkStats> spatial_stats{}; // Present when the spatial fallback ran
};

Result compare(const Outline& left, const Outline& right,
               const std::vector<Point>& witnesses = {});
// Exact signed winding. A point on any segment returns no value, even
// on a retraced edge. Open or malformed contours are invalid arguments.
std::optional<int> winding_at(const Outline& outline, const Point& point);
}
