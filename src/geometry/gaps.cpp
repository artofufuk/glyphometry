#include <glyphometry/gaps.hpp>

#include "bezier_split.hpp"
#include "segment_math.hpp"

#include <algorithm>
#include <limits>
#include <queue>

namespace glyphometry {
namespace {
using boost::multiprecision::cpp_int;
using detail::cross;
using detail::dot;
using detail::halves;
using detail::minus;

struct Stop {
  GapStatus status;
};
constexpr std::size_t hard_nodes = 131072;
constexpr unsigned hard_depth = 60;
struct Work {
  const GapLimits &limits;
  std::size_t visited{};
  std::size_t cap() const { return std::min(limits.max_nodes, hard_nodes); }
  void poll() const {
    if (limits.cancel.stop_requested())
      throw Stop{GapStatus::cancelled};
  }
  void step() {
    poll();
    if (visited >= cap())
      throw Stop{GapStatus::node_limit};
    ++visited;
  }
};
unsigned bits(cpp_int n) {
  if (n < 0)
    n = -n;
  return n == 0 ? 1u : boost::multiprecision::msb(n) + 1;
}
unsigned width(const Rational &q) {
  return std::max(bits(numerator(q)), bits(denominator(q)));
}

void validate_pair(const Outline &a, const Outline &b, const Work &work,
                   const Rational &tolerance) {
  const auto &lim = work.limits;
  work.poll();
  if (!a.units_per_em || !b.units_per_em || a.frame.empty() || b.frame.empty())
    throw Stop{GapStatus::invalid_input};
  if (a.units_per_em != b.units_per_em || a.frame != b.frame)
    throw Stop{GapStatus::incompatible_frame};
  if (width(tolerance) > std::min(lim.max_input_bits, 512u))
    throw Stop{GapStatus::bit_limit};
  if (tolerance < 0)
    throw Stop{GapStatus::invalid_input};
  std::size_t n = 0;
  unsigned input_width = width(tolerance);
  for (auto *outline : {&a, &b}) {
    for (const auto &contour : outline->contours) {
      if (contour.empty())
        throw Stop{GapStatus::invalid_input};
      for (std::size_t i = 0; i < contour.size(); ++i) {
        work.poll();
        if (++n > std::min<std::size_t>(lim.max_segments, 16384))
          throw Stop{GapStatus::segment_limit};
        const auto &seg = contour[i];
        const auto &next = contour[(i + 1) % contour.size()];
        if (seg.size() < 2 || seg.size() > 4 || next.empty())
          throw Stop{GapStatus::invalid_input};
        for (const auto &p : seg) {
          input_width = std::max({input_width, width(p.x), width(p.y)});
          if (input_width > std::min(lim.max_input_bits, 512u))
            throw Stop{GapStatus::bit_limit};
        }
      }
      for (std::size_t i = 0; i < contour.size(); ++i)
        if (contour[i].back() != contour[(i + 1) % contour.size()].front())
          throw Stop{GapStatus::invalid_input};
    }
  }
  // Conservative expression-size gate for dyadic cubic restriction and the
  // fixed-size determinant/projection formulas below (see docs/geometry.md#trace-distance).
  unsigned depth = std::min(lim.max_depth, hard_depth);
  if (256u * (input_width + depth + 8) > lim.max_intermediate_bits)
    throw Stop{GapStatus::bit_limit};
  if (a.contours.empty() || b.contours.empty())
    throw Stop{GapStatus::empty_set};
}

struct Box {
  Rational x0, x1, y0, y1;
};
Box point_box(const Point &p) { return {p.x, p.x, p.y, p.y}; }
void include(Box &r, const Point &p) {
  r.x0 = std::min(r.x0, p.x);
  r.x1 = std::max(r.x1, p.x);
  r.y0 = std::min(r.y0, p.y);
  r.y1 = std::max(r.y1, p.y);
}
Box box(const Segment &seg) {
  Box r = point_box(seg.front());
  for (const auto &p : seg)
    include(r, p);
  return r;
}
std::array<Rational, 2> horizontal_extent(const Outline &outline) {
  const auto &start = outline.contours.front().front().front().x;
  std::array<Rational, 2> range{start, start};
  for (const auto &contour : outline.contours)
    for (const auto &curve : contour)
      for (const auto &p : curve) {
        range[0] = std::min(range[0], p.x);
        range[1] = std::max(range[1], p.x);
      }
  return range;
}
Rational span(const Box &r) {
  return std::max(Rational(r.x1 - r.x0), Rational(r.y1 - r.y0));
}
Rational square(const Rational &a) { return a * a; }
Rational box_distance(const Box &a, const Box &b) {
  Rational dx =
      std::max({Rational(0), Rational(a.x0 - b.x1), Rational(b.x0 - a.x1)});
  Rational dy =
      std::max({Rational(0), Rational(a.y0 - b.y1), Rational(b.y0 - a.y1)});
  return square(dx) + square(dy);
}
Rational side(const Point &a, const Point &b, const Point &p) {
  return cross(minus(b, a), minus(p, a));
}
Point line_at(const Segment &s, const Rational &t) {
  return {s[0].x + t * (s[1].x - s[0].x), s[0].y + t * (s[1].y - s[0].y)};
}
Rational nearest_parameter(const Point &p, const Segment &seg) {
  Point d = minus(seg[1], seg[0]);
  Rational norm = dot(d, d);
  return norm == 0 ? Rational(0)
                   : std::clamp(Rational(dot(minus(p, seg[0]), d) / norm),
                                Rational(0), Rational(1));
}
struct Sample {
  Rational value, t, u;
};
Sample sample(const Point &p, const Point &q, const Rational &t,
              const Rational &u) {
  Point d = minus(p, q);
  return {dot(d, d), t, u};
}
Sample minimum_line_pair(const Segment &a, const Segment &b) {
  Point v = minus(a[1], a[0]), w = minus(b[1], b[0]), s = minus(b[0], a[0]);
  const Rational det = cross(v, w);
  if (det != 0) {
    Rational t = cross(s, w) / det, u = cross(s, v) / det;
    if (0 <= t && t <= 1 && 0 <= u && u <= 1)
      return {0, t, u};
  }
  std::optional<Sample> best;
  for (int i : {0, 1}) {
    Rational t = nearest_parameter(b[i], a), u = nearest_parameter(a[i], b);
    for (auto candidate :
         {sample(line_at(a, t), b[i], t, i), sample(a[i], line_at(b, u), i, u)})
      if (!best || candidate.value < best->value)
        best = candidate;
  }
  return *best;
}
struct Arc {
  Segment s;
  Rational start = 0, end = 1;
};
struct Cell {
  Arc a, b;
  std::size_t ia{}, ib{};
  unsigned depth{};
  char split = '.';
  std::size_t child{};
  Rational lower{};
};
struct Entry {
  Rational lower;
  std::size_t cell;
};
struct Earlier {
  bool operator()(const Entry &a, const Entry &b) const {
    return a.lower != b.lower ? a.lower > b.lower : a.cell > b.cell;
  }
};
void inspect(Cell &c, RawDistanceCertificate &proof, bool &initialized) {
  auto record = [&](const Sample &s) {
    if (!initialized || s.value < proof.squared.upper) {
      initialized = true;
      proof.squared.upper = s.value;
      proof.left_segment = c.ia;
      proof.right_segment = c.ib;
      proof.left_parameter = c.a.start + s.t * (c.a.end - c.a.start);
      proof.right_parameter = c.b.start + s.u * (c.b.end - c.b.start);
    }
  };
  if (c.a.s.size() == 2 && c.b.s.size() == 2) {
    const auto exact = minimum_line_pair(c.a.s, c.b.s);
    c.lower = exact.value;
    record(exact);
    return;
  }
  c.lower = box_distance(box(c.a.s), box(c.b.s));
  for (int t : {0, 1})
    for (int u : {0, 1})
      record(sample(t ? c.a.s.back() : c.a.s.front(),
                    u ? c.b.s.back() : c.b.s.front(), t, u));
}
std::vector<const Segment *> flatten(const Outline &o) {
  std::vector<const Segment *> result;
  for (const auto &c : o.contours)
    for (const auto &s : c)
      result.push_back(&s);
  return result;
}
template <class Node>
void write_partition(const std::vector<Node> &cells, std::size_t id,
                     std::string &out) {
  const auto &c = cells[id];
  out.push_back(c.split);
  if (c.split != '.') {
    write_partition(cells, c.child, out);
    write_partition(cells, c.child + 1, out);
  }
}

struct Polygon {
  const Contour *contour;
  Box bounds;
  int turn{};
};
bool strictly_inside_box(const Box &child, const Box &parent) {
  return parent.x0 < child.x0 && child.x1 < parent.x1 && parent.y0 < child.y0 &&
         child.y1 < parent.y1;
}
int convex_direction(const Contour &c, Work &work) {
  if (c.size() < 3)
    return 0;
  if (std::any_of(c.begin(), c.end(),
                  [](const auto &s) { return s.size() != 2; }))
    return 0;
  int direction = 0;
  for (std::size_t i = 0; i < c.size(); ++i) {
    const auto &e = c[i];
    for (std::size_t j = 0; j < c.size(); ++j) {
      if (j == i || j == (i + 1) % c.size())
        continue;
      work.step();
      int sign = side(e.front(), e.back(), c[j].front()).sign();
      if (!sign || (direction && sign != direction))
        return 0;
      direction = sign;
    }
  }
  return direction;
}
bool contains_trace(const Polygon &outer, const Contour &inner, Work &work) {
  for (const auto &edge : *outer.contour)
    for (const auto &s : inner)
      for (const auto &p : s) {
        work.step();
        if (side(edge.front(), edge.back(), p).sign() != outer.turn)
          return false;
      }
  return true;
}
std::vector<Polygon> exteriors(const Outline &o, Work &work) {
  std::vector<Polygon> polygons;
  for (const auto &c : o.contours) {
    Box b = point_box(c.front().front());
    for (const auto &s : c)
      for (const auto &p : s)
        include(b, p);
    polygons.push_back({&c, b, 0});
  }
  std::vector<Polygon> outer;
  for (auto p : polygons) {
    bool nested = false;
    for (const auto &q : polygons) {
      work.step();
      if (strictly_inside_box(p.bounds, q.bounds)) {
        nested = true;
        break;
      }
    }
    if (!nested) {
      p.turn = convex_direction(*p.contour, work);
      if (!p.turn)
        throw Stop{GapStatus::unsupported_envelope};
      for (const auto &q : outer) {
        work.step();
        if (!(p.bounds.x1 < q.bounds.x0 || q.bounds.x1 < p.bounds.x0))
          throw Stop{GapStatus::unsupported_envelope};
      }
      outer.push_back(p);
    }
  }
  for (const auto &p : polygons) {
    bool found = false;
    for (const auto &q : outer) {
      work.step();
      if (p.contour == q.contour || (strictly_inside_box(p.bounds, q.bounds) &&
                                     contains_trace(q, *p.contour, work))) {
        found = true;
        break;
      }
    }
    if (!found)
      throw Stop{GapStatus::unsupported_envelope};
  }
  return outer;
}
Rational envelope_y(const Polygon &p, const Rational &x, bool top, Work &work) {
  std::optional<Rational> best;
  for (const auto &edge : *p.contour) {
    work.step();
    const auto &a = edge.front();
    const auto &b = edge.back();
    if (x < std::min(a.x, b.x) || x > std::max(a.x, b.x))
      continue;
    Rational y;
    if (a.x == b.x)
      y = top ? std::max(a.y, b.y) : std::min(a.y, b.y);
    else
      y = a.y + (x - a.x) * (b.y - a.y) / (b.x - a.x);
    if (!best || (top ? y > *best : y < *best))
      best = y;
  }
  return *best;
}

struct ChordExterior {
  std::size_t index;
  GapInterval x;
};

ChordExterior chord_exterior(const Outline &outline, Work &work) {
  // Any strictly enclosed trace has a smaller horizontal extent. Selecting
  // this candidate only saves search; all inclusion conditions are checked.
  ChordExterior outer{};
  for (std::size_t i = 0; i < outline.contours.size(); ++i) {
    const auto &c = outline.contours[i];
    GapInterval x{c.front().front().x, c.front().front().x};
    for (const auto &s : c) {
      work.step();
      x.lower = std::min(x.lower, s.front().x);
      x.upper = std::max(x.upper, s.front().x);
    }
    if (i == 0 || x.upper - x.lower > outer.x.upper - outer.x.lower)
      outer = {i, std::move(x)};
  }
  const auto &c = outline.contours[outer.index];
  if (c.size() < 3)
    throw Stop{GapStatus::unsupported_envelope};
  const Point &p0 = c[0].front(), &p1 = c[1].front(), &p2 = c[2].front();
  const int turn = side(p0, p1, p2).sign();
  const Point center{(p0.x + p1.x + p2.x) / 3, (p0.y + p1.y + p2.y) / 3};
  if (!turn)
    throw Stop{GapStatus::unsupported_envelope};
  for (std::size_t i = 0; i < c.size(); ++i) {
    const auto &s = c[i];
    const auto &a = s.front(), &b = s.back();
    for (std::size_t j = 0; j < c.size(); ++j) {
      work.step();
      if (j != i && j != (i + 1) % c.size() &&
          side(a, b, c[j].front()).sign() != turn)
        throw Stop{GapStatus::unsupported_envelope};
    }
    if (a.x == b.x && s.size() != 2)
      throw Stop{GapStatus::unsupported_envelope};
    for (std::size_t j = 1; j < s.size(); ++j) {
      const auto &p = s[j];
      if ((b.x > a.x && p.x < s[j - 1].x) ||
          (b.x < a.x && p.x > s[j - 1].x))
        throw Stop{GapStatus::unsupported_envelope};
      if (j + 1 < s.size() &&
          (side(a, b, p).sign() == turn ||
           side(center, a, p).sign() != turn ||
           side(center, p, b).sign() != turn))
        throw Stop{GapStatus::unsupported_envelope};
    }
    for (std::size_t k = 0; k < outline.contours.size(); ++k) {
      if (k == outer.index)
        continue;
      for (const auto &inner : outline.contours[k])
        for (const auto &p : inner) {
          work.step();
          if (side(a, b, p).sign() != turn)
            throw Stop{GapStatus::unsupported_envelope};
        }
    }
  }
  return outer;
}

GapInterval projection(const Segment &s) {
  return {std::min(s.front().x, s.back().x), std::max(s.front().x, s.back().x)};
}
GapInterval intersection(const GapInterval &a, const GapInterval &b) {
  return {std::max(a.lower, b.lower), std::min(a.upper, b.upper)};
}
GapInterval height_range(const Segment &s, const GapInterval &x, bool top) {
  const auto &a = s.front(), &b = s.back();
  if (s.size() == 2) {
    if (a.x == b.x) {
      const auto &y = top ? std::max(a.y, b.y) : std::min(a.y, b.y);
      return {y, y};
    }
    const Rational slope = (b.y - a.y) / (b.x - a.x);
    Rational y0 = a.y + (x.lower - a.x) * slope;
    Rational y1 = a.y + (x.upper - a.x) * slope;
    return {std::min(y0, y1), std::max(y0, y1)};
  }
  const auto hull = box(s);
  return {hull.y0, hull.y1};
}

// A cell combines two parameter intervals. Both arcs attain every x in
// their projection intersection, even when their parameterizations differ.
struct EnvelopeCell {
  Segment body, mark;
  unsigned depth{};
  bool split_body{};
  char split = '.';
  std::size_t child{};
};

struct ProjectedLeaf {
  std::size_t cell;
  GapInterval x;
  Rational lower;
};

// Branch and bound over pairs of arcs that face each other.
class EnvelopeSearch {
 public:
  // The widths of the possible locations are only tracked for a location.
  EnvelopeSearch(const Contour &body, const Contour &mark, Work &work, bool track_location)
      : work_(work), track_location_(track_location) {
    if (body.size() > (work.cap() - work.visited) / mark.size())
      throw Stop{GapStatus::node_limit};
    for (const auto &base : body)
      for (const auto &dot : mark) {
        work.poll();
        add({base, dot});
      }
    roots_ = cells_.size();
  }

  // The lower bound of the best open pair and the upper bound of all of them.
  GapInterval bounds() const { return {active_.top().lower, *upper_}; }

  GapStatus narrow_bounds() {
    for (;;) {
      const auto first = active_.top();
      if (work_.limits.cancel.stop_requested())
        return GapStatus::cancelled;
      if (first.lower == *upper_)
        return GapStatus::exact;
      if (*upper_ - first.lower <= work_.limits.vertical_tolerance)
        return GapStatus::bounded;
      if (!room_to_split())
        return GapStatus::node_limit;
      if (cells_[first.cell].depth >= max_depth())
        return GapStatus::depth_limit;
      active_.pop();
      split(first.cell);
    }
  }

  // Each pass refines all remaining candidates in overly wide components.
  // Child projections are nested and upper bounds only decrease, so a
  // component that meets the target cannot join an overly wide one later.
  void narrow_location(const std::optional<Rational> &tolerance, ClearanceLocationResult &result) {
    for (;;) {
      const auto refine = locate_leaves(tolerance, result);
      if (work_.limits.cancel.stop_requested()) {
        result.location_status = GapStatus::cancelled;
        break;
      }
      if (!tolerance || *result.x_tolerance_met) {
        result.location_status = GapStatus::bounded;
        break;
      }
      if (refine.empty() || !room_to_split()) {
        result.location_status = refine.empty() ? GapStatus::depth_limit : GapStatus::node_limit;
        break;
      }
      for (const auto id : refine) {
        if (work_.limits.cancel.stop_requested() || !room_to_split()) break;
        split(id);
      }
    }
    // This may have split a leaf other than the head of the queue.
    while (cells_[active_.top().cell].split != '.') active_.pop();
  }

  void write_partitions(std::vector<std::string> &out) const {
    out.resize(roots_);
    for (std::size_t i = 0; i < roots_; ++i)
      write_partition(cells_, i, out[i]);
  }

 private:
  Work &work_;
  bool track_location_;
  std::size_t roots_{};
  std::vector<EnvelopeCell> cells_;
  std::vector<ProjectedLeaf> projections_;
  std::priority_queue<Entry, std::vector<Entry>, Earlier> active_;
  std::optional<Rational> upper_;

  unsigned max_depth() const { return std::min(work_.limits.max_depth, hard_depth); }
  bool room_to_split() const { return work_.cap() - work_.visited >= 2; }

  void add(EnvelopeCell cell) {
    ++work_.visited; // Both child slots are reserved before a split.
    const auto x = intersection(projection(cell.body), projection(cell.mark));
    if (x.lower <= x.upper) {
      const auto base = height_range(cell.body, x, true);
      const auto dot = height_range(cell.mark, x, false);
      const Rational upper = dot.upper - base.lower, lower = dot.lower - base.upper;
      if (!upper_ || upper < *upper_)
        upper_ = upper;
      active_.push({lower, cells_.size()});
      if (track_location_) projections_.push_back({cells_.size(), x, lower});
      cell.split_body = base.upper - base.lower >= dot.upper - dot.lower;
    }
    cells_.push_back(std::move(cell));
  }

  void split(std::size_t id) {
    auto &parent = cells_[id];
    const bool split_body = parent.split_body;
    parent.split = split_body ? 'a' : 'b';
    parent.child = cells_.size();
    EnvelopeCell child{parent.body, parent.mark, parent.depth + 1};
    auto &arc = split_body ? child.body : child.mark;
    auto [first_half, second_half] = halves(arc);
    arc = std::move(first_half);
    add(child);
    arc = std::move(second_half);
    add(std::move(child));
  }

  // A minimizer in a leaf has gap at least its lower bound and at most the
  // global upper bound. The complementary open gaps can therefore be excluded.
  // Returns the leaves to split when a range is wider than the target.
  std::vector<std::size_t> locate_leaves(const std::optional<Rational> &target, ClearanceLocationResult &result) const {
    std::vector<const ProjectedLeaf *> candidates;
    for (const auto &p : projections_)
      if (cells_[p.cell].split == '.' && p.lower <= *upper_)
        candidates.push_back(&p);
    std::sort(candidates.begin(), candidates.end(), [](const auto *a, const auto *b) {
      return a->x.lower != b->x.lower ? a->x.lower < b->x.lower : a->cell < b->cell;
    });
    result.possible_x.clear();
    if (target) result.x_tolerance_met = true;
    std::vector<std::size_t> refine;
    for (std::size_t i = 0; i < candidates.size();) {
      const auto begin = i;
      GapInterval range = candidates[i++]->x;
      while (i < candidates.size() && candidates[i]->x.lower <= range.upper) {
        range.upper = std::max(range.upper, candidates[i]->x.upper);
        ++i;
      }
      if (target && range.upper - range.lower > *target) {
        result.x_tolerance_met = false;
        for (auto j = begin; j < i; ++j)
          if (const auto id = candidates[j]->cell; cells_[id].depth < max_depth()) refine.push_back(id);
      }
      result.possible_x.push_back(std::move(range));
    }
    return refine;
  }
};

VerticalGapResult curve_clearance(const Outline &body, const Outline &mark,
                                  Work &work, ClearanceLocationResult *location,
                                  const std::optional<Rational> &x_tolerance) {
  const auto a = chord_exterior(body, work), b = chord_exterior(mark, work);
  CurveEnvelopeCertificate proof{a.index, b.index, intersection(a.x, b.x), {}, {}};
  if (proof.common_x.lower > proof.common_x.upper)
    throw Stop{GapStatus::no_common_x};
  EnvelopeSearch search(body.contours[a.index], mark.contours[b.index], work, location != nullptr);
  VerticalGapResult result;
  result.status = search.narrow_bounds();
  proof.signed_bounds = search.bounds();
  if (location) {
    search.narrow_location(x_tolerance, *location);
    proof.signed_bounds = search.bounds();
    const auto &[lower, upper] = proof.signed_bounds;
    if (result.status != GapStatus::cancelled && upper - lower <= work.limits.vertical_tolerance)
      result.status = lower == upper ? GapStatus::exact : GapStatus::bounded;
  }
  search.write_partitions(proof.partitions);
  result.bounds = proof.signed_bounds;
  result.certificate = VerticalGapCertificate{{}, std::move(proof)};
  return result;
}
} // namespace

const char *gap_status_name(GapStatus s) {
  switch (s) {
  case GapStatus::exact:
    return "exact";
  case GapStatus::bounded:
    return "bounded";
  case GapStatus::empty_set:
    return "empty_set";
  case GapStatus::no_common_x:
    return "no_common_x";
  case GapStatus::unsupported_envelope:
    return "unsupported_envelope";
  case GapStatus::invalid_input:
    return "invalid_input";
  case GapStatus::incompatible_frame:
    return "incompatible_frame";
  case GapStatus::segment_limit:
    return "segment_limit";
  case GapStatus::node_limit:
    return "node_limit";
  case GapStatus::depth_limit:
    return "depth_limit";
  case GapStatus::bit_limit:
    return "bit_limit";
  case GapStatus::cancelled:
    return "cancelled";
  }
  return "invalid_input";
}

RawDistanceResult raw_trace_distance_squared(const Outline &a, const Outline &b,
                                             const GapLimits &limits) {
  Work work{limits};
  RawDistanceResult result;
  try {
    validate_pair(a, b, work, limits.squared_tolerance);
    auto left = flatten(a), right = flatten(b);
    if (left.size() > work.cap() / right.size())
      throw Stop{GapStatus::node_limit};
    const auto roots = left.size() * right.size();
    std::vector<Cell> cells;
    std::priority_queue<Entry, std::vector<Entry>, Earlier> active;
    RawDistanceCertificate proof{};
    bool initialized = false;
    auto add = [&](Cell c) {
      work.step();
      inspect(c, proof, initialized);
      active.push({c.lower, cells.size()});
      cells.push_back(std::move(c));
    };
    for (std::size_t i = 0; i < left.size(); ++i)
      for (std::size_t j = 0; j < right.size(); ++j)
        add({{*left[i]}, {*right[j]}, i, j});
    while (true) {
      const auto current = active.top();
      proof.squared.lower = current.lower;
      if (current.lower == proof.squared.upper) {
        result.status = GapStatus::exact;
        break;
      }
      if (proof.squared.upper - current.lower <= limits.squared_tolerance) {
        result.status = GapStatus::bounded;
        break;
      }
      if (limits.cancel.stop_requested()) {
        result.status = GapStatus::cancelled;
        break;
      }
      if (work.cap() - work.visited < 2) {
        result.status = GapStatus::node_limit;
        break;
      }
      auto c = cells[current.cell];
      if (c.depth >= std::min(limits.max_depth, hard_depth)) {
        result.status = GapStatus::depth_limit;
        break;
      }
      const bool split_a = span(box(c.a.s)) >= span(box(c.b.s));
      auto &arc = split_a ? c.a : c.b;
      auto [first_half, second_half] = halves(arc.s);
      Rational middle = (arc.start + arc.end) / 2, end = arc.end;
      active.pop();
      cells[current.cell].split = split_a ? 'a' : 'b';
      cells[current.cell].child = cells.size();
      ++c.depth;
      arc.s = std::move(first_half);
      arc.end = middle;
      add(c);
      arc.s = std::move(second_half);
      arc.start = middle;
      arc.end = end;
      add(std::move(c));
    }
    proof.partitions.resize(roots);
    for (std::size_t i = 0; i < roots; ++i)
      write_partition(cells, i, proof.partitions[i]);
    result.bounds = proof.squared;
    result.certificate = std::move(proof);
  } catch (Stop e) {
    result.status = e.status;
  }
  result.visited = work.visited;
  return result;
}

namespace {
VerticalGapResult vertical_clearance(const Outline &body, const Outline &mark,
                                    const GapLimits &limits, ClearanceLocationResult *location,
                                    const std::optional<Rational> &x_tolerance) {
  Work work{limits};
  VerticalGapResult result;
  try {
    validate_pair(body, mark, work, limits.vertical_tolerance);
    if (x_tolerance) {
      if (*x_tolerance < 0) throw Stop{GapStatus::invalid_input};
      if (width(*x_tolerance) > std::min(limits.max_input_bits, 512u)) throw Stop{GapStatus::bit_limit};
    }
    auto body_x = horizontal_extent(body), mark_x = horizontal_extent(mark);
    if (body_x[1] < mark_x[0] || mark_x[1] < body_x[0])
      throw Stop{GapStatus::no_common_x};
    std::vector<Polygon> bases, marks;
    try {
      bases = exteriors(body, work);
      marks = exteriors(mark, work);
    } catch (Stop e) {
      if (e.status != GapStatus::unsupported_envelope)
        throw;
      result = curve_clearance(body, mark, work, location, x_tolerance);
      result.visited = work.visited;
      return result;
    }
    std::optional<Rational> minimum;
    for (const auto &a : bases)
      for (const auto &b : marks) {
        work.step();
        const Rational lo = std::max(a.bounds.x0, b.bounds.x0),
                       hi = std::min(a.bounds.x1, b.bounds.x1);
        if (lo > hi)
          continue;
        std::vector<Rational> xs{lo, hi};
        for (const auto *p : {&a, &b})
          for (const auto &edge : *p->contour) {
            const auto &x = edge.front().x;
            if (lo < x && x < hi)
              xs.push_back(x);
          }
        std::sort(xs.begin(), xs.end());
        xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
        bool previous_minimum = false;
        for (std::size_t i = 0; i < xs.size(); ++i) {
          const auto &x = xs[i];
          Rational d =
              envelope_y(b, x, false, work) - envelope_y(a, x, true, work);
          if (!minimum || d < *minimum) {
            minimum = d;
            if (location) location->possible_x.clear();
            previous_minimum = false;
          }
          if (location && d == *minimum) {
            // The gap is affine between consecutive vertex x coordinates.
            if (previous_minimum) location->possible_x.back().upper = x;
            else location->possible_x.push_back({x, x});
            previous_minimum = true;
          } else {
            previous_minimum = false;
          }
        }
      }
    if (!minimum)
      throw Stop{GapStatus::no_common_x};
    result.status = GapStatus::exact;
    result.bounds = GapInterval{*minimum, *minimum};
    result.certificate = VerticalGapCertificate{*minimum, {}};
    if (location) {
      auto &ranges = location->possible_x;
      // Distinct exterior pairs have disjoint x domains.
      std::sort(ranges.begin(), ranges.end(),
                [](const GapInterval &a, const GapInterval &b) { return a.lower < b.lower; });
      location->location_status = GapStatus::exact;
      if (x_tolerance)
        location->x_tolerance_met = std::all_of(ranges.begin(), ranges.end(), [&](const auto &r) {
          return r.upper - r.lower <= *x_tolerance;
        });
    }
  } catch (Stop e) {
    result.status = e.status;
    if (location) {
      location->location_status = e.status;
      location->possible_x.clear();
      location->x_tolerance_met.reset();
    }
  }
  result.visited = work.visited;
  return result;
}
} // namespace

VerticalGapResult local_vertical_clearance(const Outline &body, const Outline &mark,
                                           const GapLimits &limits) {
  return vertical_clearance(body, mark, limits, nullptr, std::nullopt);
}

ClearanceLocationResult local_vertical_clearance_location(
    const Outline &body, const Outline &mark, const GapLimits &limits,
    std::optional<Rational> x_tolerance) {
  ClearanceLocationResult result;
  result.clearance = vertical_clearance(body, mark, limits, &result, x_tolerance);
  return result;
}

ConvexRelation classify_convex_regions(const Outline &a, const Outline &b,
                                       const GapLimits &limits) {
  Work work{limits};
  try {
    validate_pair(a, b, work, limits.squared_tolerance);
    if (a.contours.size() != 1 || b.contours.size() != 1)
      return ConvexRelation::unknown;
    const Contour *ca = &a.contours[0], *cb = &b.contours[0];
    const int ta = convex_direction(*ca, work),
              tb = convex_direction(*cb, work);
    if (!ta || !tb)
      return ConvexRelation::unknown;
    bool contact = false, ain = true, bin = true, aclosed = true,
         bclosed = true;
    for (bool target_b : {true, false}) {
      const auto &walls = target_b ? *ca : *cb;
      const auto &tested = target_b ? *cb : *ca;
      bool &inside = target_b ? bin : ain;
      bool &closed = target_b ? bclosed : aclosed;
      const int turn = target_b ? ta : tb;
      for (const auto &e : walls) {
        int highest = -1;
        for (const auto &f : tested) {
          work.step();
          const int s = turn * side(e.front(), e.back(), f.front()).sign();
          highest = std::max(highest, s);
          if (s <= 0)
            inside = false;
          if (s < 0)
            closed = false;
        }
        if (highest < 0)
          return ConvexRelation::disjoint;
        if (!highest)
          contact = true;
      }
    }
    if (contact)
      return ConvexRelation::touching;
    if (aclosed && bclosed)
      return ConvexRelation::equal;
    if (bin)
      return ConvexRelation::body_strictly_contains_mark;
    if (ain)
      return ConvexRelation::mark_strictly_contains_body;
    return ConvexRelation::interiors_overlap;
  } catch (Stop) {
    return ConvexRelation::unknown;
  }
}
} // namespace glyphometry
