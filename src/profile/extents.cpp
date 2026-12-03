#include <algorithm>
#include <glyphometry/profile.hpp>
#include <stdexcept>

namespace glyphometry::profile {
std::optional<Extents> trace_extents(const Outline &o) {
  std::optional<Extents> result;
  for (const auto &contour : o.contours) {
    if (contour.empty()) throw std::invalid_argument("Empty contour");
    for (std::size_t i = 0; i < contour.size(); ++i) {
      const auto &s = contour[i];
      if (s.size() < 2 || s.size() > 4 ||
          contour[(i + 1) % contour.size()].empty() ||
          s.back() != contour[(i + 1) % contour.size()].front())
        throw std::invalid_argument("Invalid closed contour");
      const auto &p = s.front();
      if (!result)
        result = Extents{{p.x, p.x}, {p.x, p.x}, {p.y, p.y}, {p.y, p.y}};
      auto &e = *result;
      e.xmin.upper = std::min(e.xmin.upper, p.x);
      e.xmax.lower = std::max(e.xmax.lower, p.x);
      e.ymin.upper = std::min(e.ymin.upper, p.y);
      e.ymax.lower = std::max(e.ymax.lower, p.y);
      for (const auto &q : s) {
        e.xmin.lower = std::min(e.xmin.lower, q.x);
        e.xmax.upper = std::max(e.xmax.upper, q.x);
        e.ymin.lower = std::min(e.ymin.lower, q.y);
        e.ymax.upper = std::max(e.ymax.upper, q.y);
      }
    }
  }
  return result;
}
Interval subtract(const Interval &a, const Interval &b) {
  if (a.lower > a.upper || b.lower > b.upper) throw std::invalid_argument("Reversed interval");
  return {a.lower - b.upper, a.upper - b.lower};
}
Interval depth_below_baseline(const Interval& ymin) {
  if (ymin.lower > ymin.upper) throw std::invalid_argument("Reversed interval");
  return {std::max(Rational(0), Rational(-ymin.upper)), std::max(Rational(0), Rational(-ymin.lower))};
}
std::optional<Interval> positive_ratio(const Interval &a, const Interval &b) {
  if (a.lower > a.upper || b.lower > b.upper || a.lower < 0 || b.lower <= 0)
    return {};
  return Interval{a.lower / b.upper, a.upper / b.lower};
}
} // namespace glyphometry::profile
