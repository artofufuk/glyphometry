#pragma once

#include <glyphometry/measure.hpp>
#include <glyphometry/representation.hpp>

namespace glyphometry {

enum class SectionStatus { bounded, invalid_input, incompatible_frame, coincident, limit, cancelled };

struct SectionRun {
    Rational begin{}, end{};
    int left_winding{}, right_winding{};
};

struct Section {
    // Between successive bands the open interval has constant windings.
    // Outside the outermost bands both windings are zero.
    std::vector<MeasureInterval> bands;
    std::vector<SectionRun> runs;
    std::array<MeasureInterval, 7> lengths{}; // Indexed by RegionOp
    Rational uncertainty{};

    const MeasureInterval &length(RegionOp op) const { return lengths.at(static_cast<std::size_t>(op)); }
};

struct SectionResult {
    SectionStatus status = SectionStatus::invalid_input;
    std::optional<Section> section;
    WorkStats stats{};
};

// Compare the nonzero fills on origin + s * direction, for all real s.
// Lengths and tolerance are in units of s. Multiply by |direction| for
// design units. Each enclosure has width at most tolerance. A nonconstant
// segment lying along the probe returns coincident, with no measurement.
SectionResult compare_section(const Outline &left, const Outline &right, const Point &origin,
                              const Point &direction, const Rational &tolerance = Rational(1, 1024),
                              const ComparisonLimits &limits = {}, std::stop_token stop = {});

} // namespace glyphometry
