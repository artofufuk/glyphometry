#pragma once

#include "internal.hpp"
#include <array>

namespace glyphometry::verification::gap_detail {
using Range = std::array<Rational, 2>;
Rational field(const boost::json::value &, internal::Budget &);
Point polar(const Segment &, const Range &, std::size_t right_count);
Rational cross(const Point &, const Point &, const Point &);
std::vector<Point> hull(std::vector<Point>, internal::Budget &);
} // namespace glyphometry::verification::gap_detail
