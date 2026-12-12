#pragma once

#include <glyphometry/area.hpp>
#include "comparison_limits.hpp"

namespace glyphometry::detail {

// Requires a strictly negative value somewhere on the closed square.
// Return one rational witness if found, otherwise a box certified to
// contain a negative value.
AreaLocation negative_location(AreaSurface surface, unsigned bits, const ComparisonBudget &budget);

} // namespace glyphometry::detail
