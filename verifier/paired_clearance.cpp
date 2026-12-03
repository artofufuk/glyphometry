#include <glyphometry/paired_clearance_verifier.hpp>

#include <algorithm>
#include <array>
#include <set>
#include <stdexcept>

namespace glyphometry::verification {
namespace {
using Polynomial = std::vector<Rational>; // ascending powers, empty for zero

void require(bool ok, const char *reason) {
  if (!ok)
    throw std::invalid_argument(reason);
}

void trim(Polynomial &p) {
  while (!p.empty() && p.back() == 0)
    p.pop_back();
}

Rational value(const Polynomial &p, const Rational &x) {
  Rational y = 0;
  for (auto i = p.rbegin(); i != p.rend(); ++i)
    y = y * x + *i;
  return y;
}

Polynomial remainder(Polynomial a, const Polynomial &b) {
  while (a.size() >= b.size()) {
    const auto k = a.size() - b.size();
    const Rational c = a.back() / b.back();
    for (std::size_t i = 0; i < b.size(); ++i)
      a[k + i] -= c * b[i];
    trim(a);
  }
  return a;
}

Polynomial gcd(Polynomial a, Polynomial b) {
  while (!b.empty()) {
    auto r = remainder(a, b);
    if (!r.empty()) {
      const auto lead = r.back();
      for (auto &c : r)
        c /= lead;
    }
    a = std::move(b);
    b = std::move(r);
  }
  return a;
}

Rational power(Rational x, std::size_t n) {
  Rational out = 1;
  while (n--)
    out *= x;
  return out;
}

// Res(p,q) vanishes if p and q share any complex root. Degree is at most
// three here. The Euclidean identity avoids a determinant of polynomials.
Rational resultant(Polynomial p, Polynomial q) {
  Rational factor = 1;
  while (q.size() > 1) {
    const auto m = p.size() - 1, n = q.size() - 1;
    auto r = remainder(p, q);
    if (r.empty())
      return 0;
    if ((m * n) % 2)
      factor = -factor;
    factor *= power(q.back(), m - (r.size() - 1));
    p = std::move(q);
    q = std::move(r);
  }
  return q.empty() ? Rational(0)
                   : Rational(factor * power(q.front(), p.size() - 1));
}

// At a fixed abscissa the selected ordinate is a zero of
// z -> Res_t(x(t)-abscissa, y(t)-z). Its degree is at most deg(x).
Polynomial ordinate_polynomial(const Polynomial &x, const Polynomial &y) {
  Polynomial h(x.size());
  for (std::size_t i = 0; i < x.size(); ++i) {
    auto ordinate = y;
    ordinate[0] -= i;
    trim(ordinate);
    Rational coefficient = resultant(x, ordinate);
    Polynomial basis{1};
    for (std::size_t j = 0; j < x.size(); ++j) {
      if (j == i)
        continue;
      coefficient /= Rational(i) - j;
      basis.push_back(0);
      for (std::size_t k = basis.size() - 1; k > 0; --k)
        basis[k] = basis[k - 1] - j * basis[k];
      basis[0] *= -Rational(j);
    }
    for (std::size_t k = 0; k < basis.size(); ++k)
      h[k] += coefficient * basis[k];
  }
  trim(h);
  require(h.size() > 1, "invalid ordinate polynomial");
  return h;
}

int sign(const Rational &x) { return (x > 0) - (x < 0); }

Polynomial square_free(const Polynomial &p) {
  if (p.size() <= 1)
    return p;
  Polynomial derivative;
  for (std::size_t i = 1; i < p.size(); ++i)
    derivative.push_back(i * p[i]);
  auto divisor = gcd(p, derivative);
  Polynomial r = p, out(p.size() - divisor.size() + 1);
  while (r.size() >= divisor.size()) {
    const auto k = r.size() - divisor.size();
    const Rational c = r.back() / divisor.back();
    out[k] = c;
    for (std::size_t i = 0; i < divisor.size(); ++i)
      r[k + i] -= c * divisor[i];
    trim(r);
  }
  return out;
}

// Sturm variations count roots in (a,b]; the additional endpoint check
// includes a. Removing repeated factors preserves tangencies as one root.
int roots(const Polynomial &poly, const GapInterval &domain) {
  if (poly.size() <= 1)
    return 0;
  auto p = square_free(poly);
  int previous_a = 0, previous_b = 0,
      count = value(p, domain.lower) == 0 ? 1 : 0;
  Polynomial q;
  for (std::size_t i = 1; i < p.size(); ++i)
    q.push_back(i * p[i]);
  while (!p.empty()) {
    const int a = sign(value(p, domain.lower)),
              b = sign(value(p, domain.upper));
    if (a) {
      if (previous_a && a != previous_a)
        ++count;
      previous_a = a;
    }
    if (b) {
      if (previous_b && b != previous_b)
        --count;
      previous_b = b;
    }
    if (q.empty())
      break;
    auto r = remainder(p, q);
    for (auto &c : r)
      c = -c;
    p = std::move(q);
    q = std::move(r);
  }
  return count;
}

Polynomial coefficients(const Segment &points, bool horizontal) {
  static constexpr int binomial[4][4] = {{1}, {1, 1}, {1, 2, 1}, {1, 3, 3, 1}};
  Polynomial difference, p;
  for (const auto &point : points)
    difference.push_back(horizontal ? point.x : point.y);
  const auto degree = difference.size() - 1;
  for (std::size_t i = 0; i <= degree; ++i) {
    p.push_back(binomial[degree][i] * difference[0]);
    for (std::size_t j = 1; j < difference.size() - i; ++j)
      difference[j - 1] = difference[j] - difference[j - 1];
  }
  trim(p);
  return p;
}

struct Real {
  Polynomial x, y;
  Rational t0 = 0, t1 = 1;

  explicit Real(const Rational &r) : y{r}, t1(0) {}

  // Solve the increasing equation x(t)=0 and return y(t). Both coordinate
  // functions are strictly monotone on the interior of the selected arc.
  Real(Segment arc, const Rational &abscissa, bool inverse = false) {
    if (inverse)
      for (auto &p : arc)
        std::swap(p.x, p.y);
    if (arc.front().x > arc.back().x)
      std::reverse(arc.begin(), arc.end());
    require(arc.front().x <= abscissa && abscissa <= arc.back().x,
            "query outside selected arc");
    x = coefficients(arc, true);
    y = coefficients(arc, false);
    x[0] -= abscissa;
    if (arc.front().x == abscissa)
      t1 = 0;
    else if (arc.back().x == abscissa)
      t0 = 1;
    else if (x.size() == 2)
      t0 = t1 = -x[0] / x[1];
  }

  GapInterval bounds() const {
    const auto a = value(y, t0), b = value(y, t1);
    return {std::min(a, b), std::max(a, b)};
  }

  void refine() {
    if (t0 == t1)
      return;
    const Rational t = (t0 + t1) / 2;
    const int s = sign(value(x, t));
    if (s <= 0)
      t0 = t;
    if (s >= 0)
      t1 = t;
  }

  Polynomial equation() const {
    if (t0 == t1)
      return {-value(y, t0), 1};
    return ordinate_polynomial(x, y);
  }
};

int compare(Real a, Real b) {
  std::optional<Polynomial> pa, pb, common;
  for (unsigned i = 0; i <= 384; ++i) {
    const auto aa = a.bounds(), bb = b.bounds();
    if (aa.upper < bb.lower)
      return -1;
    if (aa.lower > bb.upper)
      return 1;
    if (aa.lower == aa.upper && bb.lower == bb.upper)
      return 0;
    if (i == 32 || i == 96 || i == 192 || i == 384) {
      if (!common) {
        pa = a.equation();
        pb = b.equation();
        common = gcd(*pa, *pb);
      }
      const GapInterval overlap{std::max(aa.lower, bb.lower),
                                std::min(aa.upper, bb.upper)};
      if (common->size() > 1 && roots(*pa, aa) == 1 && roots(*pb, bb) == 1 &&
          roots(*common, overlap) > 0)
        return 0;
    }
    a.refine();
    b.refine();
  }
  throw std::invalid_argument("algebraic separation limit");
}

void limited(const Rational &q, unsigned bits) {
  auto n = numerator(q);
  if (n < 0)
    n = -n;
  require((n >> bits) == 0 && (denominator(q) >> bits) == 0,
          "rational bit limit");
}

void ordered(const GapInterval &r, unsigned bits) {
  limited(r.lower, bits);
  limited(r.upper, bits);
  require(r.lower <= r.upper, "reversed interval");
}

void outline(const Outline &o, std::size_t limit) {
  require(!o.contours.empty() && o.contours.size() <= limit,
          "invalid contour count");
  for (const auto &c : o.contours) {
    require(!c.empty() && c.size() <= limit, "segment limit");
    limit -= c.size();
    for (std::size_t i = 0; i < c.size(); ++i) {
      const auto &s = c[i];
      require(s.size() >= 2 && s.size() <= 4, "invalid arc degree");
      for (const auto &p : s) {
        limited(p.x, 128);
        limited(p.y, 128);
      }
      const auto &next = c[(i + 1) % c.size()];
      require(!next.empty() && s.back() == next.front(), "open contour");
    }
  }
}

struct Mark {
  Rational x0, x1, floor;
};

Mark rectangle(const Outline &o) {
  outline(o, 4);
  require(o.contours.size() == 1 && o.contours.front().size() == 4,
          "mark requires four sides");
  std::set<Rational> xs, ys;
  std::set<Point> vertices;
  for (const auto &s : o.contours.front()) {
    const auto &p = s.front(), &q = s.back();
    require(s.size() == 2 && ((p.x == q.x) != (p.y == q.y)),
            "invalid rectangle side");
    xs.insert(p.x);
    ys.insert(p.y);
    vertices.insert(p);
  }
  require(xs.size() == 2 && ys.size() == 2 && vertices.size() == 4,
          "invalid rectangle corners");
  return {*xs.begin(), *xs.rbegin(), *ys.begin()};
}

// A single transverse top crossing has exterior winding zero above and
// winding +/-1 immediately below. Other body traces may even self-intersect
// below that crossing. The swept domain lies strictly inside this arc.
Segment branch(const Outline &body, const Mark &mark, const GapInterval &window,
               bool left) {
  const GapInterval sweep{mark.x0 + window.lower, mark.x1 + window.upper};
  for (const auto &contour : body.contours)
    for (const auto &candidate : contour) {
      Segment arc = candidate;
      if (arc.front().x > arc.back().x)
        std::reverse(arc.begin(), arc.end());
      if (!(arc.front().x < sweep.lower && sweep.upper < arc.back().x))
        continue;
      if (!std::is_sorted(
              arc.begin(), arc.end(),
              [](const Point &a, const Point &b) { return a.x < b.x; }))
        continue;
      auto order_y = [left](const Point &a, const Point &b) {
        return left ? a.y < b.y : a.y > b.y;
      };
      if (!order_y(arc.front(), arc.back()) ||
          !std::is_sorted(arc.begin(), arc.end(), order_y))
        continue;
      std::optional<Rational> competitor;
      for (const auto &c : body.contours)
        for (const auto &s : c) {
          if (&s == &candidate)
            continue;
          const auto [a, b] = std::minmax_element(
              s.begin(), s.end(),
              [](const Point &p, const Point &q) { return p.x < q.x; });
          if (a->x > sweep.upper || b->x < sweep.lower)
            continue;
          for (const auto &p : s)
            if (!competitor || *competitor < p.y)
              competitor = p.y;
        }
      if (competitor && compare(Real(arc, left ? sweep.lower : sweep.upper),
                                Real(*competitor)) <= 0)
        continue;
      const Rational edge = left ? mark.x1 : mark.x0;
      for (auto &p : arc) {
        p.x -= edge;
        p.y = mark.floor - p.y;
      }
      return arc;
    }
  throw std::invalid_argument("unverified swept upper envelope");
}

struct Superlevel {
  int optimum_against_level;
  std::optional<std::pair<Real, Real>> feasible;
};

struct Sweep {
  Segment left, right;
  GapInterval domain;

  // The first branch decreases and the second increases. Their superlevel
  // sets are opposite closed half intervals clipped to the query domain.
  Superlevel level(const Rational &h) const {
    const auto &a = domain.lower, &b = domain.upper;
    const Real height(h);
    const int left_start = compare(Real(left, a), height);
    const int right_end = compare(Real(right, b), height);
    if (left_start < 0 || right_end < 0)
      return {-1, {}};
    if (a == b)
      return {std::min(left_start, right_end), std::pair{Real(a), Real(b)}};
    auto start =
        compare(Real(right, a), height) >= 0 ? Real(a) : Real(right, h, true);
    auto end =
        compare(Real(left, b), height) >= 0 ? Real(b) : Real(left, h, true);
    const int relation = compare(start, end);
    if (relation > 0)
      return {-1, {}};
    // A positive-length intersection has a strict interior witness.
    // A singleton here is a threshold crossing or a domain endpoint
    // where at least one branch attains the level.
    return {-relation, std::pair{std::move(start), std::move(end)}};
  }
};

void within(const GapInterval &part, const GapInterval &domain) {
  ordered(part, 4096);
  require(domain.lower <= part.lower && part.upper <= domain.upper,
          "shift outside query domain");
}

void check(const Outline &body, const Outline &left, const Outline &right,
           const PairedClearanceQuery &q, const PairedClearanceProof &p) {
  require(body.units_per_em && body.units_per_em == left.units_per_em &&
              body.units_per_em == right.units_per_em && !body.frame.empty() &&
              body.frame == left.frame && body.frame == right.frame,
          "incompatible frames or units");
  ordered(q.shifts, 128);
  limited(q.threshold, 128);
  require(q.depth >= 1 && q.depth <= 48, "invalid refinement depth");
  within(p.optimum_x, q.shifts);
  ordered(p.optimum_gap, 4096);
  if (p.feasible_inner)
    within(*p.feasible_inner, q.shifts);
  if (p.feasible_outer)
    within(*p.feasible_outer, q.shifts);
  outline(body, 512);
  const auto l = rectangle(left), r = rectangle(right);
  require(l.x1 < r.x0, "unordered or touching marks");
  const Sweep sweep{branch(body, l, q.shifts, true),
                    branch(body, r, q.shifts, false), q.shifts};

  // F-G strictly decreases. An interior maximizer is its unique zero;
  // otherwise the appropriate domain endpoint maximizes min(F,G).
  const auto &x = p.optimum_x;
  if (q.shifts.lower < x.lower)
    require(compare(Real(sweep.left, x.lower), Real(sweep.right, x.lower)) >= 0,
            "incorrect lower maximizing shift");
  if (x.upper < q.shifts.upper)
    require(compare(Real(sweep.left, x.upper), Real(sweep.right, x.upper)) <= 0,
            "incorrect upper maximizing shift");
  require(sweep.level(p.optimum_gap.lower).optimum_against_level >= 0,
          "incorrect lower maximum clearance");
  require(sweep.level(p.optimum_gap.upper).optimum_against_level <= 0,
          "incorrect upper maximum clearance");
  const auto actual = sweep.level(q.threshold).feasible;
  if (actual) {
    require(p.feasible_outer.has_value(), "lost feasible shifts");
    const auto &[lo, hi] = *actual;
    require(compare(Real(p.feasible_outer->lower), lo) <= 0 &&
                compare(hi, Real(p.feasible_outer->upper)) <= 0,
            "outer interval excludes a feasible shift");
    if (p.feasible_inner)
      require(compare(lo, Real(p.feasible_inner->lower)) <= 0 &&
                  compare(Real(p.feasible_inner->upper), hi) <= 0,
              "inner interval includes an infeasible shift");
  } else {
    require(!p.feasible_inner, "inner interval for an empty feasible set");
  }
}
} // namespace

bool verify_paired_clearance(const Outline &body, const Outline &left,
                             const Outline &right,
                             const PairedClearanceQuery &query,
                             const PairedClearanceProof &proof,
                             std::string &reason) {
  try {
    check(body, left, right, query, proof);
    reason.clear();
    return true;
  } catch (const std::exception &e) {
    reason = e.what();
    return false;
  }
}
} // namespace glyphometry::verification
