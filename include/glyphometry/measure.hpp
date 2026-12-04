#pragma once

#include <glyphometry/geometry.hpp>
#include <array>
#include <cstddef>
#include <stop_token>

namespace glyphometry {

enum class RegionOp : std::size_t {
    left,
    right,
    set_union,
    intersection,
    added,
    removed,
    symmetric_difference
};

struct MeasureInterval {
    Rational lower{}, upper{};
    friend bool operator==(const MeasureInterval &, const MeasureInterval &) = default;
};

struct RegionMeasures {
    MeasureInterval area, moment_x, moment_y;
    std::optional<MeasureInterval> centroid_x, centroid_y;
    friend bool operator==(const RegionMeasures &, const RegionMeasures &) = default;
};

struct MeasureLimits {
    unsigned max_depth = 6, curve_depth = 2;
    std::size_t max_cells = 4097, max_work = 1'000'000;
    std::size_t max_segments = 2048, max_pieces = 8192;
};

enum class MeasureStatus { bounded, invalid_input, unsupported, limit, cancelled };
enum class MomentRule { cell_extrema, signed_integral };
enum class MeasureStop {
    complete,
    depth_limit,
    cell_limit,
    work_limit,
    invalid_outline,
    incompatible_frame,
    coordinate_bits,
    segment_limit,
    piece_limit,
    invalid_limits,
    cancelled
};

struct MeasureCertificate {
    unsigned curve_depth{}, max_depth{};
    std::array<Rational, 4> box{}; // xmin, ymin, xmax, ymax
    std::string tree;
    std::array<RegionMeasures, 7> regions;
    // Certificates assembled with the original aggregate use its replay rule.
    MomentRule moment_rule = MomentRule::cell_extrema;
};

struct MeasureResult {
    MeasureStatus status = MeasureStatus::bounded;
    MeasureStop stop = MeasureStop::complete;
    std::size_t cells{}, work{}, pieces{};
    std::optional<MeasureCertificate> certificate;
};

// The input values are borrowed only for the duration of this call.
// Calls are independent, deterministic for fixed budgets, and thread safe.
MeasureResult measure_regions(const Outline &left, const Outline &right, const MeasureLimits &limits = {},
                              std::stop_token cancel = {});

// Integrals of w, w x, w y, w x^2, w x y and w y^2 over the plane, where w is
// the winding number of the outline. Positive orientation is counterclockwise.
// Where every winding lies in {0, s} for one sign s, the values are s times the
// exact measures of the nonzero fill.
struct WindingMoments {
    Rational area{}, moment_x{}, moment_y{}, moment_xx{}, moment_xy{}, moment_yy{};
    friend bool operator==(const WindingMoments &, const WindingMoments &) = default;
};

// Throws std::invalid_argument for a segment that is not a line, quadratic or
// cubic, or for a contour that does not close.
WindingMoments winding_moments(const Outline &outline);

enum class FillStop { complete, invalid_outline, not_simple, contours_meet, depth_limit, winding_undecided };

// Exact measures of the regularized nonzero fill. The result is complete when
// subdivision proves that every contour is a simple closed curve and that
// distinct contours are disjoint. Each contour then bounds one face of the
// nesting forest, and face_winding[i] is the winding just inside contour i.
// The moments are positive for any orientation and any winding values.
struct FillMoments {
    FillStop stop = FillStop::complete;
    WindingMoments moments;
    std::vector<int> face_winding, parent;
};

FillMoments fill_moments(const Outline &outline, unsigned max_depth = 20);

} // namespace glyphometry
