#pragma once

#include <glyphometry/glyph_math.hpp>
#include <stop_token>

namespace glyphometry::detail {
std::optional<HorizontalDistance> horizontal_distance(const Outline &, const Outline &,
                                                       const Rational &, std::stop_token);
} // namespace glyphometry::detail
