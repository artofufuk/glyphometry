#pragma once

#include <glyphometry/area.hpp>

namespace glyphometry {

using DesignCell = AreaCell;
using AxisBox = AreaLocation;

struct JoinOptions {
    // The largest allowed unsigned turn is atan(max_tangent).
    // Zero requests exact, regular G1 continuity.
    Rational max_tangent{};
    unsigned bits = 20; // Location and peak refinement, 0..64.
};

enum class JoinFault { stationary_incoming, stationary_outgoing, nonacute, kink };

struct JoinFinding {
    std::size_t contour{}, segment{}; // Node at the start of segment.
    JoinFault fault{};
    // A closed box containing a failing instance. Equal ends give an
    // exact witness. The location need not maximize the angle.
    AxisBox location;
    // For a regular acute kink, enclose max |cross|/dot over the cell.
    std::optional<MeasureInterval> peak_tangent;
};

struct JoinAudit {
    // Nodes with a zero endpoint derivative at any corner take precedence
    // over those exceeding the angle limit at a corner. Neither is tested
    // for newly introduced defects.
    std::size_t stationary_corners{}, outside_corners{}, within{};
    std::vector<JoinFinding> findings;
};

struct JoinResult {
    std::optional<JoinAudit> audit;
    StopReason stop_reason = StopReason::none;
    WorkStats stats{};
};

// Check the entire bilinear cell at every node regular and within the
// threshold at all four masters. One finding per failing node in contour
// order. A stopped query never returns a partial audit.
[[nodiscard]] JoinResult audit_joins(DesignCell cell, const JoinOptions &options = {},
                                     const ComparisonLimits &limits = {}, std::stop_token stop = {});

} // namespace glyphometry
