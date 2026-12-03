#include "gap_predicates.hpp"
#include <algorithm>

namespace glyphometry::verification::gap_detail {
using internal::Budget;
using internal::need;
namespace json = boost::json;
Rational field(const json::value &v, Budget &budget) {
  // Distances and attaining parameters can have more bits than a coordinate.
  budget.poll();
  const auto &s = v.as_string();
  const auto cap = std::min<unsigned>(
      4096, 32 * (std::min<unsigned>(budget.limits.input_bits, 256) + 8u));
  need(!s.empty() && s.size() <= 2 * (cap / 3 + 2) + 2, "distance field size");
  const std::string token(s);
  const std::string_view view(token);
  auto slash = view.find('/');
  auto part_ok = [&](std::string_view part, bool signed_part) {
    if (signed_part && part.starts_with('-'))
      part.remove_prefix(1);
    return !part.empty() && part.size() <= cap / 3 + 2 &&
           (part.size() == 1 || part.front() != '0') &&
           std::all_of(part.begin(), part.end(),
                       [](char c) { return c >= '0' && c <= '9'; });
  };
  need(part_ok(view.substr(0, slash), true) &&
           (slash == view.npos || (part_ok(view.substr(slash + 1), false) &&
                                   view.substr(slash + 1) != "0")),
       "distance field syntax");
  Rational q(token);
  auto fits = [&](boost::multiprecision::cpp_int n) {
    if (n < 0)
      n = -n;
    return n == 0 || boost::multiprecision::msb(n) < cap;
  };
  need(fits(numerator(q)) && fits(denominator(q)) && q.str() == token,
       "distance field encoding");
  return q;
}

// The coefficient of z^j in product[(1-u_i)+u_i*z] is the total polar-form
// weight of control j. Evaluate directly from the original input on each leaf.
Point polar(const Segment &s, const Range &r, std::size_t right_count) {
  const auto n = s.size() - 1;
  if (r[0] == 0 && r[1] == 1)
    return s[right_count];
  if (!right_count && r[0] == 0)
    return s.front();
  if (right_count == n && r[1] == 1)
    return s.back();
  std::array<Rational, 4> w{1, 0, 0, 0};
  for (std::size_t i = 0; i < n; ++i) {
    const auto &t = i < n - right_count ? r[0] : r[1];
    for (std::size_t j = i + 1; j > 0; --j)
      w[j] = (1 - t) * w[j] + t * w[j - 1];
    w[0] *= 1 - t;
  }
  Point p;
  for (std::size_t i = 0; i <= n; ++i) {
    p.x += s[i].x * w[i];
    p.y += s[i].y * w[i];
  }
  return p;
}
Rational cross(const Point &a, const Point &b, const Point &p) {
  return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}
std::vector<Point> hull(std::vector<Point> pts, Budget &budget) {
  std::sort(pts.begin(), pts.end());
  need(pts.size() >= 3 &&
           std::adjacent_find(pts.begin(), pts.end()) == pts.end(),
       "repeated polygon vertex");
  auto chain = [&](auto begin, auto end) {
    std::vector<Point> c;
    for (auto it = begin; it != end; ++it) {
      budget.visit();
      while (c.size() >= 2 && cross(c[c.size() - 2], c.back(), *it) <= 0)
        c.pop_back();
      c.push_back(*it);
    }
    c.pop_back();
    return c;
  };
  auto bottom = chain(pts.begin(), pts.end()),
       top = chain(pts.rbegin(), pts.rend());
  bottom.insert(bottom.end(), top.begin(), top.end());
  return bottom;
}
} // namespace glyphometry::verification::gap_detail
