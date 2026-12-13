#pragma once

#include <glyphometry/atlas.hpp>

#include <limits>

namespace glyphometry {

struct PlacedBox {
    std::optional<GridBox> box; // Local extent. Empty glyphs have no box.
    FixedPoint origin{};
};

struct PlacementEdge {
    std::size_t index{};       // First run entry reaching this edge.
    std::int64_t clearance{};  // At the chosen translation. Negative means clipping.
    bool operator==(const PlacementEdge &) const = default;
};

struct RunPlacement {
    GridBox bounds;           // Union at the supplied origins.
    GridBox translations;     // All optimal integer shifts, inclusive.
    FixedPoint translation;   // Optimum nearest the preferred shift.
    std::uint64_t overflow{}; // Least uniform expansion of the viewport.
    PlacementEdge left, bottom, right, top;
};

// Minimize the largest overrun on any edge by moving the whole run.
// All coordinates use one grid. Returns nullopt if every box is absent.
// Inverted boxes throw invalid_argument. An unrepresentable result throws
// overflow_error, including when a translation interval cannot be stored.
[[nodiscard]] std::optional<RunPlacement> fit_run(std::span<const PlacedBox> run, GridBox viewport,
                                                   FixedPoint preferred = {});

enum class BoxAnchor { minimum, center, maximum };

// Exact shift from the selected anchor of current to that of reference.
// A center can move by a half grid unit.
[[nodiscard]] Point anchor_shift(GridBox current, GridBox reference,
                                 BoxAnchor horizontal = BoxAnchor::center, BoxAnchor vertical = BoxAnchor::center);

struct SlotFitOptions {
    std::size_t max_moves = std::numeric_limits<std::size_t>::max();
    // Round frame and envelope edges outwards after this positive scaling.
    std::uint32_t numerator = 1, denominator = 1;
};

struct SlotShift {
    std::size_t index{};
    GlyphId glyph{};
    FixedPoint translation{};
    bool operator==(const SlotShift &) const = default;
};

struct SlotFit {
    std::uint64_t padding{};
    // Only moved slots, in input order. Subtract each translation from
    // the drawing origin to preserve text layout.
    std::vector<SlotShift> moves;
};

// Minimum uniform padding when at most max_moves slots can be moved.
// Every shift is integral in the output grid and fixed across the axis.
[[nodiscard]] SlotFit fit_slots(std::span<const AtlasBounds> slots, SlotFitOptions options = {});

} // namespace glyphometry
