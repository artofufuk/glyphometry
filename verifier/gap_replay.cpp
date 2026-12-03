#include "gap_wire.hpp"
#include "gap_predicates.hpp"
#include <algorithm>
#include <array>
#include <glyphometry/gap_verifier.hpp>

namespace glyphometry::verification {
namespace {
using internal::Budget;
using internal::need;
namespace json = boost::json;
using gap_detail::Range;
using gap_detail::cross;
using gap_detail::field;
using gap_detail::hull;
using gap_detail::polar;

Rational delta2(const Point &p, const Point &q) {
  Rational x = p.x - q.x, y = p.y - q.y;
  return x * x + y * y;
}
Rational point_segment2(const Point &p, const Point &a, const Point &b) {
  Rational length = delta2(a, b);
  if (length == 0)
    return delta2(p, a);
  Rational projection = (p.x - a.x) * (b.x - a.x) + (p.y - a.y) * (b.y - a.y);
  if (projection <= 0)
    return delta2(p, a);
  if (projection >= length)
    return delta2(p, b);
  Rational area = cross(a, b, p);
  return area * area / length;
}
Rational line_lower(const Point &a, const Point &b, const Point &c,
                    const Point &d) {
  auto split = [&](const Point &p, const Point &q, const Point &x,
                   const Point &y) {
    return cross(p, q, x).sign() * cross(p, q, y).sign() < 0;
  };
  if (split(a, b, c, d) && split(c, d, a, b))
    return 0;
  return std::min({point_segment2(a, c, d), point_segment2(b, c, d),
                   point_segment2(c, a, b), point_segment2(d, a, b)});
}
std::array<Range, 2> coordinate_bounds(const Segment &s, const Range &r) {
  Point p = polar(s, r, 0);
  std::array<Range, 2> bounds{Range{p.x, p.x}, Range{p.y, p.y}};
  for (std::size_t i = 1; i < s.size(); ++i) {
    p = polar(s, r, i);
    for (std::size_t k = 0; k < 2; ++k) {
      auto &interval = bounds[k];
      const auto &v = k ? p.y : p.x;
      interval[0] = std::min(interval[0], v);
      interval[1] = std::max(interval[1], v);
    }
  }
  return bounds;
}
Rational read_tree(const Segment &a, const Segment &b, Range t, Range u,
                   std::string_view text, std::size_t &cursor, unsigned depth,
                   Budget &budget) {
  budget.visit();
  need(cursor < text.size() && depth <= 60,
       "incomplete or excessive clearance partition");
  char opcode = text[cursor++];
  if (opcode == '.') {
    if (a.size() == 2 && b.size() == 2)
      return line_lower(polar(a, t, 0), polar(a, t, 1), polar(b, u, 0),
                        polar(b, u, 1));
    auto l = coordinate_bounds(a, t), r = coordinate_bounds(b, u);
    Rational distance = 0;
    for (int k = 0; k < 2; ++k) {
      Rational gap = std::max({Rational(0), Rational(l[k][0] - r[k][1]),
                               Rational(r[k][0] - l[k][1])});
      distance += gap * gap;
    }
    return distance;
  }
  need(opcode == 'a' || opcode == 'b', "unknown clearance partition token");
  auto &v = opcode == 'a' ? t : u;
  Rational end = v[1], m = (v[0] + end) / 2;
  v[1] = m;
  Rational lo = read_tree(a, b, t, u, text, cursor, depth + 1, budget);
  v[0] = m;
  v[1] = end;
  Rational hi = read_tree(a, b, t, u, text, cursor, depth + 1, budget);
  return std::min(lo, hi);
}
std::vector<const Segment *> segments(const Outline &o) {
  std::vector<const Segment *> s;
  for (const auto &c : o.contours)
    for (const auto &arc : c)
      s.push_back(&arc);
  return s;
}
void raw_replay(const Outline &a, const Outline &b, const json::value &proof,
                Budget &budget) {
  const auto &obj =
      internal::object(proof, {"method", "squared", "attained", "partition"});
  auto left = segments(a), right = segments(b);
  const auto cap = std::min<std::size_t>(budget.limits.pieces, 131072);
  need(!left.empty() && !right.empty() && left.size() <= cap / right.size(),
       "empty raw traces or pair budget");
  const auto &bounds = internal::array(obj.at("squared"), 2);
  Rational lo = field(bounds[0], budget), hi = field(bounds[1], budget);
  need(lo >= 0 && lo <= hi, "invalid squared bounds");
  const auto &w = internal::array(obj.at("attained"), 4);
  auto i = internal::index(w[0], left.size() - 1),
       j = internal::index(w[2], right.size() - 1);
  Rational t = field(w[1], budget), u = field(w[3], budget);
  need(0 <= t && t <= 1 && 0 <= u && u <= 1, "witness outside trace");
  need(delta2(polar(*left[i], {t, t}, 0), polar(*right[j], {u, u}, 0)) == hi,
       "distance upper witness");
  const auto &roots =
      internal::array(obj.at("partition"), left.size() * right.size());
  std::optional<Rational> minimum;
  std::size_t tree_id = 0, total = 0;
  for (auto s : left)
    for (auto q : right) {
      const auto &text = roots[tree_id++].as_string();
      need(text.size() <= cap - total, "clearance partition size");
      total += text.size();
      std::size_t pos = 0;
      Rational bound = read_tree(*s, *q, {0, 1}, {0, 1},
                                 {text.data(), text.size()}, pos, 0, budget);
      need(pos == text.size(), "extra clearance partition nodes");
      if (!minimum || bound < *minimum)
        minimum = bound;
    }
  need(*minimum == lo, "distance lower coverage");
}
struct Boundary {
  std::vector<Point> cycle;
  Range domain;
};
std::vector<Boundary> boundaries(const Outline &outline, Budget &budget) {
  struct Candidate {
    const Contour *c;
    Range x;
    Rational width;
  };
  std::vector<Candidate> in;
  for (const auto &c : outline.contours) {
    Range x{c[0][0].x, c[0][0].x};
    for (const auto &s : c)
      for (const auto &p : s) {
        budget.visit();
        x[0] = std::min(x[0], p.x);
        x[1] = std::max(x[1], p.x);
      }
    in.push_back({&c, x, x[1] - x[0]});
  }
  std::stable_sort(in.begin(), in.end(), [](const auto &a, const auto &b) {
    return a.width > b.width;
  });
  std::vector<Boundary> out;
  for (const auto &candidate : in) {
    const auto &c = *candidate.c;
    bool hidden = false;
    for (const auto &ext : out) {
      budget.visit();
      if (candidate.x[1] < ext.domain[0] || candidate.x[0] > ext.domain[1])
        continue;
      for (std::size_t i = 0; i < ext.cycle.size(); ++i)
        for (auto &s : c)
          for (const auto &p : s) {
            budget.visit();
            need(cross(ext.cycle[i], ext.cycle[(i + 1) % ext.cycle.size()], p) >
                     0,
                 "uncertified interior contour");
          }
      hidden = true;
      break;
    }
    if (hidden)
      continue;
    std::vector<Point> vertices;
    for (const auto &s : c) {
      need(s.size() == 2, "curved exterior");
      vertices.push_back(s.front());
    }
    const auto boundary = hull(vertices, budget);
    need(boundary.size() == vertices.size(),
         "nonconvex or non-strict exterior");
    auto normalize = [](std::vector<Point> &pts) {
      std::rotate(pts.begin(), std::min_element(pts.begin(), pts.end()),
                  pts.end());
    };
    normalize(vertices);
    if (vertices != boundary) {
      std::reverse(vertices.begin(), vertices.end());
      normalize(vertices);
    }
    need(vertices == boundary, "invalid exterior traversal");
    out.push_back({boundary, candidate.x});
  }
  return out;
}
Range edge_y(const Point &p, const Point &q, const Rational &x) {
  if (p.x == q.x)
    return {std::min(p.y, q.y), std::max(p.y, q.y)};
  Rational y = ((q.x - x) * p.y + (x - p.x) * q.y) / (q.x - p.x);
  return {y, y};
}
GapInterval vertical_replay(const Outline &a, const Outline &b,
                     const json::value &proof, Budget &budget,
                     gap_detail::LocationCover *locations = nullptr) {
  const auto &obj = internal::object(proof, {"method", "signed_gap"});
  Rational claimed = field(obj.at("signed_gap"), budget);
  auto base = boundaries(a, budget), mark = boundaries(b, budget);
  std::optional<Rational> infimum;
  // Minimize over all edge pairs. On a pair of nonvertical edges the signed
  // difference is affine on the closed intersection of the two x intervals.
  for (const auto &ca : base)
    for (const auto &cb : mark)
      for (std::size_t i = 0; i < ca.cycle.size(); ++i)
        for (std::size_t j = 0; j < cb.cycle.size(); ++j) {
          budget.visit();
          const auto &p = ca.cycle[i];
          const auto &q = ca.cycle[(i + 1) % ca.cycle.size()];
          const auto &r = cb.cycle[j];
          const auto &s = cb.cycle[(j + 1) % cb.cycle.size()];
          Rational lo = std::max(std::min(p.x, q.x), std::min(r.x, s.x));
          Rational hi = std::min(std::max(p.x, q.x), std::max(r.x, s.x));
          if (lo > hi)
            continue;
          auto gap_at = [&](const Rational &x) -> Rational {
            return edge_y(r, s, x)[0] - edge_y(p, q, x)[1];
          };
          const Rational left = gap_at(lo), right = gap_at(hi);
          const Rational &least = std::min(left, right);
          if (!infimum || least < *infimum)
            infimum = least;
          if (locations && least == claimed) {
            // An affine difference is minimal at the endpoint with the
            // smaller value, or throughout the span if both values tie.
            const Range x{left == least ? lo : hi, right == least ? hi : lo};
            locations->include(x, budget);
          }
        }
  need(infimum && *infimum == claimed, "vertical envelope value or domain");
  return {claimed, claimed};
}
} // namespace
boost::json::value gap_payload(const RawDistanceCertificate &c) {
  json::array partition;
  for (const auto &tree : c.partitions)
    partition.emplace_back(tree);
  return json::object{
      {"method", "raw-trace-distance-squared/1"},
      {"squared", json::array{c.squared.lower.str(), c.squared.upper.str()}},
      {"attained", json::array{c.left_segment, c.left_parameter.str(),
                               c.right_segment, c.right_parameter.str()}},
      {"partition", std::move(partition)}};
}
boost::json::value gap_payload(const VerticalGapCertificate &c) {
  if (c.curve)
    return curve_gap_payload(*c.curve);
  return json::object{{"method", "local-vertical-exterior-polygons/1"},
                      {"signed_gap", c.signed_gap.str()}};
}
void check_gap(const Outline &a, const Outline &b, const json::value &proof,
               Budget &budget) {
  const auto method = internal::string(proof.as_object().at("method"));
  if (method == "raw-trace-distance-squared/1")
    raw_replay(a, b, proof, budget);
  else if (method == "local-vertical-exterior-polygons/1")
    vertical_replay(a, b, proof, budget);
  else if (method == "local-vertical-chord-envelopes/1")
    replay_curve_gap(a, b, proof, budget);
  else
    throw std::invalid_argument("unknown clearance method");
}

GapInterval check_clearance_location(const Outline &a, const Outline &b,
                                     const json::value &proof, Budget &budget,
                                     std::vector<GapInterval> *possible_x) {
  const auto &obj = internal::object(proof, {"clearance", "possible_x"});
  const auto &clearance = obj.at("clearance");
  const auto method = internal::string(clearance.as_object().at("method"));
  gap_detail::LocationCover locations;
  GapInterval bounds;
  if (method == "local-vertical-exterior-polygons/1")
    bounds = vertical_replay(a, b, clearance, budget, &locations);
  else if (method == "local-vertical-chord-envelopes/1")
    bounds = replay_curve_gap(a, b, clearance, budget, &locations);
  else
    throw std::invalid_argument("unknown vertical clearance location method");
  locations.check(obj.at("possible_x"), budget, possible_x);
  return bounds;
}
std::string encode_raw_distance(const Inputs &inputs,
                                const RawDistanceCertificate &proof) {
  return wrap_evidence(inputs, "clearance-v1",
                       json::serialize(gap_payload(proof)));
}
std::string encode_vertical_gap(const Inputs &inputs,
                                const VerticalGapCertificate &proof) {
  return wrap_evidence(inputs, "clearance-v1",
                       json::serialize(gap_payload(proof)));
}
std::string encode_clearance_location(const Inputs &inputs,
                                      const ClearanceLocationCertificate &proof) {
  json::array intervals;
  for (const auto &x : proof.possible_x)
    intervals.emplace_back(json::array{x.lower.str(), x.upper.str()});
  const json::object payload{{"clearance", gap_payload(proof.clearance)},
                             {"possible_x", std::move(intervals)}};
  return wrap_evidence(inputs, "clearance-location-v1", json::serialize(payload));
}
} // namespace glyphometry::verification
