#pragma once

#include <glyphometry/fixed_font.hpp>
#include <glyphometry/grid_bounds.hpp>

namespace glyphometry {

struct AtlasSlot {
    GlyphId glyph{};
    // Omit to use the union of the two endpoint boxes for this glyph.
    std::optional<GridBox> frame;
};

struct AtlasOptions {
    std::size_t axis{};
    FixedRange range{}; // Inclusive, signed 16.16 in fvar user space.
    std::vector<std::int32_t> fixed; // Empty selects defaults. The swept axis is ignored.
    unsigned ppem_scale = 1;
};

enum class AtlasEdge { none, left, bottom, right, top };

struct AtlasRun {
    FixedRange range;
    std::uint64_t padding{}; // Raw drawing grid units, per side.
    GlyphId glyph{};         // A witness when padding is positive.
    AtlasEdge edge = AtlasEdge::none;
    bool operator==(const AtlasRun &) const = default;
};

struct AtlasBand {
    FixedRange range;
    std::uint64_t padding{};
    [[nodiscard]] std::uint64_t count() const noexcept;
    bool operator==(const AtlasBand &) const = default;
};

struct AtlasBounds {
    GlyphId glyph{};
    std::optional<GridBox> frame, envelope;
    bool operator==(const AtlasBounds &) const = default;
};

struct AtlasProfile {
    unsigned scale{};           // Raw drawing grid units per font unit.
    std::size_t positions{};    // Reachable ticks within the requested range.
    std::vector<AtlasBounds> slots;
    std::vector<AtlasRun> runs; // Complete partition in user coordinates.
    // Changes in the widest safe interval, including changes in tie winner.
    std::vector<AtlasBand> frontier;
    [[nodiscard]] std::optional<AtlasBand> widest(std::uint64_t padding) const;
    // Minimum padding for at least this many consecutive signed 16.16 settings.
    [[nodiscard]] std::optional<AtlasBand> fit(std::uint64_t count) const;
    // All maximal closed user intervals safe at the given padding.
    [[nodiscard]] std::vector<FixedRange> safe_ranges(std::uint64_t padding) const;
    // Earliest worst run intersected with the specified user interval.
    [[nodiscard]] AtlasRun required(FixedRange range) const;
};

struct AtlasResult {
    std::optional<AtlasProfile> profile;
    StopReason stop_reason = StopReason::none;
    WorkStats stats{};
};

// One frame per distinct glyph. Ties prefer the lowest glyph ID, then left,
// bottom, right, top. Equal-width bands prefer the earliest start.
// A stopped call returns no partial profile.
[[nodiscard]] AtlasResult atlas_profile(const FixedFont &font, std::span<const AtlasSlot> slots,
                                        const AtlasOptions &options,
                                        const ComparisonLimits &limits = {.max_work = 500'000'000},
                                        std::stop_token stop = {});

} // namespace glyphometry
