#pragma once

#include "comparison_limits.hpp"
#include <glyphometry/grid_bounds.hpp>

namespace glyphometry::detail {

// Enforce per-glyph layout limits while accumulating work over a scan.
void validate_grid(const FixedGlyph &glyph, GridBox frame, const ComparisonBudget &budget);

} // namespace glyphometry::detail
