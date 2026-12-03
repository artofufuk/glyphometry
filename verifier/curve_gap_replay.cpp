#include "gap_predicates.hpp"
#include "gap_wire.hpp"
#include <algorithm>

namespace glyphometry::verification {
namespace {
namespace json = boost::json;
using gap_detail::cross;
using gap_detail::Range;
using internal::Budget;
using internal::need;

Range ordered(const Rational &a, const Rational &b) {
  return {std::min(a, b), std::max(a, b)};
}
Range overlap(const Range &a, const Range &b) {
  return {std::max(a[0], b[0]), std::min(a[1], b[1])};
}

Range prove_exterior(const Outline &outline, std::size_t exterior,
                     Budget &budget) {
  const auto &curve = outline.contours.at(exterior);
  std::vector<Point> vertices;
  for (const auto &s : curve) {
    budget.visit();
    vertices.push_back(s.front());
  }
  const auto polygon = gap_detail::hull(vertices, budget);
  need(polygon.size() == vertices.size(), "degenerate chord polygon");
  // The hull is strictly convex and counterclockwise. Reject any traversal
  // other than one entire cycle in either orientation, including star polygons.
  const std::size_t n = vertices.size();
  const auto origin = static_cast<std::size_t>(
      std::find(polygon.begin(), polygon.end(), vertices.front()) -
      polygon.begin());
  const int turn = vertices[1] == polygon[(origin + 1) % n] ? 1 : -1;
  const Point center{(vertices[0].x + vertices[1].x + vertices[2].x) / 3,
                     (vertices[0].y + vertices[1].y + vertices[2].y) / 3};
  Range domain{vertices[0].x, vertices[0].x};
  for (std::size_t i = 0; i < n; ++i) {
    budget.visit();
    const auto &s = curve[i];
    const auto &p = s.front(), &q = s.back();
    const auto j = (origin + (turn > 0 ? i : n - i)) % n;
    need(p == polygon[j], "chord hull traversal");
    domain[0] = std::min(domain[0], p.x);
    domain[1] = std::max(domain[1], p.x);
    const int direction = Rational(q.x - p.x).sign();
    need(direction || s.size() == 2, "curved vertical segment");
    for (std::size_t k = 1; k < s.size(); ++k) {
      need(Rational(s[k].x - s[k - 1].x).sign() * direction >= 0,
           "unproved x-monotonicity");
      if (k + 1 == s.size())
        break;
      // The open arc stays inside its private angular sector and outside
      // the chord polygon's interior. Distinct arcs meet only at their ends.
      const Point &c = s[k];
      need(cross(center, p, c).sign() == turn &&
               cross(center, c, q).sign() == turn &&
               cross(p, q, c).sign() * turn <= 0,
           "control outside chord sector");
    }
  }
  // The chord polygon lies inside the Jordan curve (allowing shared boundary).
  // Strict containment gives a fill collar, even if hidden traces retrace,
  // self-intersect or wind contrary to the exterior.
  for (std::size_t i = 0; i < outline.contours.size(); ++i) {
    if (i == exterior)
      continue;
    for (const auto &s : outline.contours[i])
      for (const Point &p : s)
        for (const auto &edge : curve) {
          budget.visit();
          need(cross(edge.front(), edge.back(), p).sign() == turn,
               "uncontained trace in chord-envelope selection");
        }
  }
  return domain;
}

// Independently restrict the recorded input polynomial by evaluating the
// original blossom at the requested dyadic parameters, including both ends.
Segment restricted(const Segment &s, const Range &t) {
  Segment local;
  for (std::size_t i = 0; i < s.size(); ++i)
    local.push_back(gap_detail::polar(s, t, i));
  return local;
}
Range section_y(const Segment &s, const Range &common, bool body) {
  const Point &p = s.front(), &q = s.back();
  if (s.size() > 2) {
    const auto [lo, hi] = std::minmax_element(
        s.begin(), s.end(),
        [](const Point &a, const Point &b) { return a.y < b.y; });
    return {lo->y, hi->y};
  }
  if (p.x == q.x) {
    const Rational y = body ? std::max(p.y, q.y) : std::min(p.y, q.y);
    return {y, y};
  }
  auto at = [&](const Rational &x) -> Rational {
    return ((q.x - x) * p.y + (x - p.x) * q.y) / (q.x - p.x);
  };
  return ordered(at(common[0]), at(common[1]));
}

struct CurveMinimum {
  const Rational &claimed_upper;
  gap_detail::LocationCover *locations;
  std::optional<Range> bounds;

  void include(const Range &x, const Range &local, Budget &budget) {
    if (!bounds) {
      bounds = local;
    } else {
      (*bounds)[0] = std::min((*bounds)[0], local[0]);
      (*bounds)[1] = std::min((*bounds)[1], local[1]);
    }
    // A strict lower bound above the global upper excludes this leaf.
    // Equality can still contain a minimizer, even on a shared endpoint.
    if (locations && local[0] <= claimed_upper)
      locations->include(x, budget);
  }
};

void check_tree(const Segment &a, const Segment &b, Range t, Range u,
                std::string_view tree, std::size_t &pos, unsigned depth,
                CurveMinimum &minimum, Budget &budget) {
  budget.visit();
  need(depth <= 60 && pos < tree.size(),
       "incomplete or excessive chord partition");
  const char opcode = tree[pos++];
  if (opcode != '.') {
    need(opcode == 'a' || opcode == 'b', "unknown chord partition opcode");
    Range &cut = opcode == 'a' ? t : u;
    const Rational end = cut[1], mid = (cut[0] + end) / 2;
    cut[1] = mid;
    check_tree(a, b, t, u, tree, pos, depth + 1, minimum, budget);
    cut = {mid, end};
    check_tree(a, b, t, u, tree, pos, depth + 1, minimum, budget);
    return;
  }
  const Segment left = restricted(a, t), right = restricted(b, u);
  // Monotonicity and continuity prove these are the actual closed projection
  // intervals. Their intersection includes an x attained by both subarcs,
  // including when that intersection is a singleton.
  const Range x = overlap(ordered(left.front().x, left.back().x),
                          ordered(right.front().x, right.back().x));
  if (x[0] > x[1])
    return;
  const Range body = section_y(left, x, true),
              mark = section_y(right, x, false);
  // At the same x (e.g. the midpoint of the common interval), both section
  // values exist. Their difference is <= this upper bound. Covering every
  // such section by every segment pair supplies the global lower bound.
  const Range local{mark[0] - body[1], mark[1] - body[0]};
  minimum.include(x, local, budget);
}
Range read_range(const json::value &v, Budget &budget) {
  const auto &pair = internal::array(v, 2);
  return {gap_detail::field(pair[0], budget),
          gap_detail::field(pair[1], budget)};
}
} // namespace

GapInterval replay_curve_gap(const Outline &body, const Outline &mark,
                      const json::value &proof, Budget &budget,
                      gap_detail::LocationCover *locations) {
  const auto &obj =
      internal::object(proof, {"method", "body_exterior", "mark_exterior",
                               "common_x", "signed_bounds", "partition"});
  need(!body.contours.empty() && !mark.contours.empty(),
       "empty chord selection");
  auto i = internal::index(obj.at("body_exterior"), body.contours.size() - 1);
  auto j = internal::index(obj.at("mark_exterior"), mark.contours.size() - 1);
  const auto &a = body.contours[i], &b = mark.contours[j];
  const auto cap = std::min<std::size_t>(budget.limits.pieces, 131072);
  need(!a.empty() && !b.empty() && a.size() <= cap / b.size(),
       "chord pair budget");
  const auto &partition =
      internal::array(obj.at("partition"), a.size() * b.size());
  const Range body_x = prove_exterior(body, i, budget);
  const Range mark_x = prove_exterior(mark, j, budget);
  const Range x = overlap(body_x, mark_x);
  need(x[0] <= x[1] && read_range(obj.at("common_x"), budget) == x,
       "incorrect common x domain");
  const Range claimed = read_range(obj.at("signed_bounds"), budget);
  need(claimed[0] <= claimed[1], "reversed signed gap bounds");
  std::size_t root = 0, tokens = 0;
  CurveMinimum minimum{claimed[1], locations, {}};
  for (const Segment &s : a)
    for (const Segment &q : b) {
      const auto &tree = partition[root++].as_string();
      need(tree.size() <= cap - tokens, "chord partition budget");
      tokens += tree.size();
      std::size_t pos = 0;
      check_tree(s, q, {0, 1}, {0, 1}, {tree.data(), tree.size()}, pos, 0,
                 minimum, budget);
      need(pos == tree.size(), "extra chord partition nodes");
    }
  need(minimum.bounds && *minimum.bounds == claimed, "chord envelope bounds mismatch");
  return {claimed[0], claimed[1]};
}

json::value curve_gap_payload(const CurveEnvelopeCertificate &c) {
  auto range = [](const GapInterval &r) {
    return json::array{r.lower.str(), r.upper.str()};
  };
  json::array trees;
  for (const auto &tree : c.partitions)
    trees.emplace_back(tree);
  return json::object{{"method", "local-vertical-chord-envelopes/1"},
                      {"body_exterior", c.body_exterior},
                      {"mark_exterior", c.mark_exterior},
                      {"common_x", range(c.common_x)},
                      {"signed_bounds", range(c.signed_bounds)},
                      {"partition", std::move(trees)}};
}
} // namespace glyphometry::verification
