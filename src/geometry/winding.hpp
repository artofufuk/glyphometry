#pragma once

#include <glyphometry/geometry.hpp>

namespace glyphometry::detail {

// Signed crossings of the rightward ray. The segment is already validated.
// Only a point on the trace has no winding.
std::optional<int> ray_winding(const Segment &segment, const Point &query);

} // namespace glyphometry::detail
