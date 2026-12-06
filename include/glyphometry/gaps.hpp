#pragma once

#include <cstddef>
#include <glyphometry/geometry.hpp>
#include <stop_token>

namespace glyphometry {

struct GapInterval {
  Rational lower, upper;
  friend bool operator==(const GapInterval &, const GapInterval &) = default;
};

enum class GapStatus {
  exact,
  bounded,
  empty_set,
  no_common_x,
  unsupported_envelope,
  invalid_input,
  incompatible_frame,
  segment_limit,
  node_limit,
  depth_limit,
  bit_limit,
  cancelled
};
const char *gap_status_name(GapStatus status);

struct GapLimits {
  std::size_t max_segments = 4096; // Total across both selections.
  std::size_t max_nodes = 8192;    // Pair cells, or polygon work units.
  unsigned max_depth = 24;         // Total dyadic splits per root-to-leaf path.
  unsigned max_input_bits = 256;
  unsigned max_intermediate_bits = 65536;
  Rational squared_tolerance = 1; // Width in squared font units.
  std::stop_token cancel;
  Rational vertical_tolerance = Rational(1) / 64; // Width in linear font units.
};

struct RawDistanceCertificate {
  GapInterval squared;
  std::size_t left_segment{}, right_segment{}; // Contour-major indices.
  Rational left_parameter, right_parameter;
  // One prefix tree for every pair in left-major order. '.' is a leaf.
  // 'a' or 'b' bisects the left or right parameter, low child first.
  std::vector<std::string> partitions;
};

struct RawDistanceResult {
  GapStatus status = GapStatus::invalid_input;
  VerificationStatus verification = VerificationStatus::not_run;
  std::optional<GapInterval> bounds;
  std::optional<RawDistanceCertificate> certificate;
  std::size_t visited{};
};

// Measures every selected raw trace, including interior and cancelled traces.
RawDistanceResult raw_trace_distance_squared(const Outline &body,
                                             const Outline &mark,
                                             const GapLimits &limits = {});

struct CurveEnvelopeCertificate {
  std::size_t body_exterior{}, mark_exterior{}; // Selected contour indices.
  GapInterval common_x, signed_bounds;
  // One dyadic pair tree per exterior segment pair, body-major order.
  // 'a' splits the body, 'b' the mark, and '.' closes a leaf.
  std::vector<std::string> partitions;
};
struct VerticalGapCertificate {
  Rational signed_gap; // Exact polygon method only, when curve is disengaged.
  std::optional<CurveEnvelopeCertificate> curve{};
};
struct VerticalGapResult {
  GapStatus status = GapStatus::invalid_input;
  VerificationStatus verification = VerificationStatus::not_run;
  std::optional<GapInterval> bounds;
  std::optional<VerticalGapCertificate> certificate;
  std::size_t visited{};
};

// Signed infimum of lower(mark,x) - upper(body,x) on the common closed x
// domain. Supports disjoint-x convex polygon exteriors, or one exterior per
// selection with x-monotone Bezier caps outside a strictly convex chord
// polygon. Additional traces may lie strictly within an exterior chord polygon.
VerticalGapResult local_vertical_clearance(const Outline &body,
                                           const Outline &mark,
                                           const GapLimits &limits = {});

struct ClearanceLocationCertificate {
  VerticalGapCertificate clearance;
  std::vector<GapInterval> possible_x;
};
struct ClearanceLocationResult {
  VerticalGapResult clearance;
  // Sorted disjoint closed intervals in horizontal font units. For polygons
  // this is the exact minimizer set. Curved envelopes may admit other x.
  std::vector<GapInterval> possible_x;
  GapStatus location_status = GapStatus::invalid_input;
  // Present when a width was requested and a complete cover is available.
  std::optional<bool> x_tolerance_met;
};

// A location target bounds the width of each connected output interval.
// An exact flat polygon minimum can have positive width.
ClearanceLocationResult local_vertical_clearance_location(
    const Outline &body, const Outline &mark, const GapLimits &limits = {},
    std::optional<Rational> x_tolerance = std::nullopt);

enum class ConvexRelation {
  unknown,
  disjoint,
  touching,
  interiors_overlap,
  body_strictly_contains_mark,
  mark_strictly_contains_body,
  equal
};
// Relationship of two single, strictly convex, filled line polygons.
// Touching means shared boundary points and disjoint interiors.
ConvexRelation classify_convex_regions(const Outline &body, const Outline &mark,
                                       const GapLimits &limits = {});

} // namespace glyphometry
