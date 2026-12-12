#pragma once

#include <glyphometry/measure.hpp>
#include <glyphometry/representation.hpp>
#include <array>
#include <cstdint>

namespace glyphometry {

// The two outlines of a motion must already be in point correspondence.
// All four outlines use the same coordinate frame and units per em.
struct OutlineMotion {
    const Outline &start;
    const Outline &end;
};

struct SweepOptions {
    Rational tolerance{1, 1024}; // Width in design units, not squared units.
    unsigned max_depth = 72;     // Total bisections on a path, at most 96.
};

enum class SweepStatus { bounded, empty, invalid_input, incompatible_masters, limit, cancelled };
enum class SweepDecision { clear, within, undecided };

struct SweepPosition {
    std::size_t contour{}, segment{};
    Rational parameter{};
};

struct SweepWitness {
    SweepPosition left, right;
    Rational axis{};
    Point point_left, point_right;
};

// A preorder forest, one root per ordered segment pair, left major.
// A support leaf indexes two corners of the restricted difference net.
// A Bernstein leaf minimizes the squared-distance coefficients in time.
// A zero leaf gives the unconditional lower bound zero.
enum class SweepStep : std::uint8_t { zero, support, bernstein, split_left, split_right, split_axis };
struct SweepNode {
    SweepStep step{};
    std::uint8_t first{}, second{};
};

struct SweepCertificate {
    std::array<std::string, 4> hashes; // Left start/end, then right start/end.
    std::vector<SweepNode> partition;
    MeasureInterval distance2;
    SweepWitness witness;

    // Compare the global minimum to a nonnegative clearance. Equality
    // belongs to "within". No square root enters the decision.
    [[nodiscard]] SweepDecision compare(const Rational &clearance) const;
    [[nodiscard]] MeasureInterval distance(unsigned fractional_bits = 32) const;
};

struct SweepResult {
    SweepStatus status = SweepStatus::invalid_input;
    std::optional<SweepCertificate> certificate;
    bool target_met{};
    WorkStats stats{};
};

// Global minimum between the two moving boundaries, with one shared
// interpolation parameter in [0,1]. A depth or leaf ceiling may yield a
// wider enclosure. Cancellation and hard work stops return no proof.
[[nodiscard]] SweepResult sweep_clearance(OutlineMotion left, OutlineMotion right,
                                          const SweepOptions &options = {}, const ComparisonLimits &limits = {},
                                          std::stop_token stop = {});

} // namespace glyphometry
