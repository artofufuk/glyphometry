#pragma once

#include <glyphometry/variable.hpp>

namespace glyphometry {

struct GridBox {
    std::int64_t xmin{}, ymin{}, xmax{}, ymax{};
    bool operator==(const GridBox &) const = default;
};

// Bounds of every stored point, including off-curve controls and isolated
// anchors. The entire int64_t domain is valid. Empty input returns nullopt.
[[nodiscard]] std::optional<GridBox> control_bounds(std::span<const FixedPoint> points) noexcept;

// Smallest closed integer box containing the entire quadratic trace, in
// the input grid. Ends are inclusive. Bit 0 marks an on-curve point.
// Isolated on-curve anchors contribute no trace. Empty traces return nullopt.
// Reject inconsistent topology or coordinates outside [-2^45, 2^45].
[[nodiscard]] std::optional<GridBox> grid_bounds(std::span<const FixedPoint> points,
                                                 std::span<const std::uint8_t> flags, std::span<const unsigned> ends);

struct ClipOptions {
    std::size_t axis{};
    std::int16_t first{}, last{};    // Inclusive post-avar F2DOT14 ticks
    std::vector<std::int16_t> fixed; // Empty selects defaults. The swept axis is ignored.
    // Raw grid coordinates, scale() units per font unit. If omitted,
    // use the smallest box containing the first and last instances.
    std::optional<GridBox> box;
};

struct ClipSides {
    bool left{}, bottom{}, right{}, top{};
    bool operator==(const ClipSides &) const = default;
};

struct ClipRun {
    std::int16_t first{}, last{};
    ClipSides sides;
    bool operator==(const ClipRun &) const = default;
};

struct ClipProfile {
    std::optional<GridBox> frame;
    std::optional<GridBox> envelope;
    std::size_t vertices{}, outside{};
    // Maximal, inclusive, nonempty runs of the same violating sides.
    std::vector<ClipRun> runs;
};

struct ClipResult {
    std::optional<ClipProfile> profile;
    StopReason stop_reason = StopReason::none;
    WorkStats stats{};
};

// Scan every requested tick. Touching the boundary is allowed.
// Cancellation or exhaustion discards all partial results.
[[nodiscard]] ClipResult clip_profile(const FixedGlyph &glyph, const ClipOptions &options,
                                      const ComparisonLimits &limits = {.max_work = 100'000'000},
                                      std::stop_token stop = {});

} // namespace glyphometry
