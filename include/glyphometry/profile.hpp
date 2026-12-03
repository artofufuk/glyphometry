#pragma once

#include <glyphometry/geometry.hpp>

namespace glyphometry::profile {

// A hull bounds the coordinate on every segment. An endpoint is an attained
// value. These two facts enclose each coordinate extremum of the raw trace.
struct Interval {
  Rational lower, upper;
};
struct Extents {
  Interval xmin, xmax, ymin, ymax;
};
std::optional<Extents> trace_extents(const Outline &outline);
Interval subtract(const Interval &a, const Interval &b);
Interval depth_below_baseline(const Interval& ymin);
std::optional<Interval> positive_ratio(const Interval &a, const Interval &b);
} // namespace glyphometry::profile
