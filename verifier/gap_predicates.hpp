#pragma once

#include "internal.hpp"
#include <glyphometry/gaps.hpp>
#include <array>
#include <map>

namespace glyphometry::verification::gap_detail {
using Range = std::array<Rational, 2>;
Rational field(const boost::json::value &, internal::Budget &);
Point polar(const Segment &, const Range &, std::size_t right_count);
Rational cross(const Point &, const Point &, const Point &);
std::vector<Point> hull(std::vector<Point>, internal::Budget &);

// Canonical closed union. Adjacent intervals that share an endpoint coalesce.
class LocationCover {
public:
  void include(Range x, internal::Budget &budget);
  void check(const boost::json::value &claim, internal::Budget &budget,
             std::vector<GapInterval> *verified) const;

private:
  std::map<Rational, Rational> intervals;
};
} // namespace glyphometry::verification::gap_detail
