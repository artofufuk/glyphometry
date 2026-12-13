#pragma once

#include <glyphometry/measure.hpp>
#include <glyphometry/variable.hpp>

namespace glyphometry {

struct AxisInterval {
    std::size_t axis;
    Rational lower, upper;
};

struct DeviationOptions {
    // Normalized coordinates after avar. Unspecified axes default to zero.
    // If present, fixed must have one coordinate per axis. Ranges override it.
    std::vector<AxisInterval> ranges;
    std::vector<Rational> fixed;
    Rational threshold{}; // Nonnegative distance in font units.
    unsigned bits = 20;   // Absolute width in squared units <= 2^(-bits).
    std::size_t max_vertices = 4096;
    std::size_t max_corner_controls = 262144;
};

enum class DeviationRelation { below, equal, above };

struct DeviationLocation {
    std::vector<Rational> normalized;
    std::size_t contour{}, segment{};
    MeasureInterval parameter;
};

struct InterpolationDeviation {
    std::size_t cells{}, vertices{};
    Rational control_squared{}; // Maximum over corresponding control points.
    MeasureInterval peak_squared; // Maximum over corresponding curve points.
    DeviationRelation relation = DeviationRelation::equal;
    // Absent for zero deviation. Contains a point attaining at least the
    // lower bound and, when above, strictly exceeding the threshold.
    std::optional<DeviationLocation> location;
};

struct DeviationResult {
    std::optional<InterpolationDeviation> report;
    StopReason stop_reason = StopReason::none;
    WorkStats stats{};
};

// Compare a continuous gvar model to the multilinear blend of the outer
// corners. Segment indices and curve parameters are held in correspondence.
// Throws invalid_argument on a malformed slice and Unsupported on a tuple
// discontinuity. A stopped computation returns no partial maximum.
[[nodiscard]] DeviationResult interpolation_deviation(const VariableGlyph &glyph,
                                                       const DeviationOptions &options,
                                                       const ComparisonLimits &limits = {},
                                                       std::stop_token stop = {});

struct AxisSample {
    std::size_t axis;
    Rational normalized;
};

// For fixed_26_6 and binary32, evaluate drawings on the product of active
// knots and additional per-axis samples. The curve parameter still varies
// continuously. The report makes no assertion between sampled positions.
[[nodiscard]] DeviationResult sampled_deviation(const VariableGlyph &glyph, const DeviationOptions &options,
                                                OutlineSampling sampling, std::span<const AxisSample> additional = {},
                                                const ComparisonLimits &limits = {}, std::stop_token stop = {});

struct LatticeOptions {
    std::size_t axis{};
    std::int16_t first{}, last{}; // Inclusive post-avar ticks, 16384 per unit.
    std::vector<std::int16_t> fixed; // Omit for zero. The varying entry is ignored.
    Rational threshold{};
    unsigned bits = 20;
};

// Compare every encoded tick to the linear blend of the two endpoint
// drawings. The curve parameter remains continuous. No assumption of
// continuity in the variation coordinate is needed.
[[nodiscard]] DeviationResult lattice_deviation(const FixedGlyph &glyph, const LatticeOptions &options,
                                                const ComparisonLimits &limits = {.max_work = 100'000'000},
                                                std::stop_token stop = {});

struct AxisPlanLimits {
    std::size_t max_work = 100'000'000;
    std::size_t max_candidates = 256;
    std::size_t max_stored_knots = 262144;
    ComparisonLimits query{};
};

struct RejectedSpan {
    std::size_t first{}, last{}; // Indices in candidates.
    GlyphId glyph{};             // This glyph exceeds the threshold on the span.
};

struct AxisPlan {
    std::size_t glyphs{};
    std::vector<Rational> candidates;
    std::vector<Rational> retained;
    std::vector<std::size_t> minimum_intervals;
    std::vector<RejectedSpan> rejected;
    MeasureInterval peak_squared;
};

struct AxisPlanResult {
    std::optional<AxisPlan> plan;
    StopReason stop_reason = StopReason::none;
    WorkStats stats{};
};

// Find a smallest common subsequence of candidate knots that meets the
// continuous outline error limit. Requires exactly one varying axis.
// The endpoints are mandatory. An empty selection means every glyph.
// This is an approximation plan, not a rewrite of the source font.
[[nodiscard]] AxisPlanResult plan_axis(const VariableFont &font, const DeviationOptions &options,
                                       std::span<const GlyphId> selection = {},
                                       const AxisPlanLimits &limits = {}, std::stop_token stop = {});

} // namespace glyphometry
