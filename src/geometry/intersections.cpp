#include <glyphometry/glyph_math.hpp>
#include "polynomial.hpp"

#include <algorithm>
#include <stdexcept>

namespace glyphometry {
namespace {

using detail::Polynomial;

std::vector<Rational> coordinates(const Segment &s, Rational Point::*a) {
    std::vector<Rational> c;
    for (const auto &p : s)
        c.push_back(p.*a);
    return c;
}

Rational cross(const Point &a, const Point &b) { return a.x * b.y - a.y * b.x; }
Point minus(const Point &a, const Point &b) { return {a.x - b.x, a.y - b.y}; }

// The implicit equation f(x, y) = 0 of the curve through a segment, evaluated
// on the curve of another segment as a polynomial in its parameter.
class Implicit {
    Polynomial x_, y_;
    bool line_ = false;
    Point origin_, direction_;

public:
    explicit Implicit(const Segment &s) {
        x_ = detail::from_bezier(coordinates(s, &Point::x));
        y_ = detail::from_bezier(coordinates(s, &Point::y));
        if (x_.size() == 1 && y_.size() == 1)
            throw std::invalid_argument("Intersections need segments that are not a single point");
        // Collinear controls lie on one line, whose equation is linear.
        origin_ = s.front();
        for (const auto &p : s)
            if (p != origin_) {
                direction_ = minus(p, origin_);
                break;
            }
        line_ = std::all_of(s.begin(), s.end(), [&](const Point &p) { return cross(direction_, minus(p, origin_)) == 0; });
    }

    // f evaluated at (X(t), Y(t)).
    Polynomial on(const Polynomial &X, const Polynomial &Y) const {
        if (line_) {
            // cross(direction, (X, Y) - origin)
            return detail::subtract(detail::multiply({direction_.x}, detail::subtract(Y, {origin_.y})),
                                    detail::multiply({direction_.y}, detail::subtract(X, {origin_.x})));
        }
        // Bezout matrix of p(t) = x(t) - X and q(t) = y(t) - Y:
        // (p(s) q(t) - p(t) q(s)) / (s - t) = sum B_ij s^i t^j, with
        // B_ij = sum_k p_(j+k+1) q_(i-k) - p_(i-k) q_(j+k+1). Its determinant
        // vanishes exactly where p and q have a common root, that is on the
        // curve. Coefficients are polynomials in the other parameter.
        const std::size_t n = std::max(x_.size(), y_.size()) - 1;
        std::vector<Polynomial> p(n + 1), q(n + 1);
        for (std::size_t m = 0; m <= n; ++m) {
            p[m] = {m < x_.size() ? x_[m] : Rational(0)};
            q[m] = {m < y_.size() ? y_[m] : Rational(0)};
        }
        p[0] = detail::subtract(p[0], X);
        q[0] = detail::subtract(q[0], Y);
        std::vector<std::vector<Polynomial>> B(n, std::vector<Polynomial>(n, Polynomial{0}));
        for (std::size_t i = 0; i < n; ++i)
            for (std::size_t j = 0; j < n; ++j)
                for (std::size_t k = 0; k <= std::min(i, n - 1 - j); ++k)
                    B[i][j] = detail::add(B[i][j], detail::subtract(detail::multiply(p[j + k + 1], q[i - k]),
                                                                    detail::multiply(p[i - k], q[j + k + 1])));
        return determinant(B);
    }

private:
    static Polynomial determinant(const std::vector<std::vector<Polynomial>> &m) {
        const std::size_t n = m.size();
        if (n == 1)
            return m[0][0];
        Polynomial d{0};
        for (std::size_t c = 0; c < n; ++c) {
            std::vector<std::vector<Polynomial>> minor;
            for (std::size_t r = 1; r < n; ++r) {
                std::vector<Polynomial> row;
                for (std::size_t k = 0; k < n; ++k)
                    if (k != c)
                        row.push_back(m[r][k]);
                minor.push_back(std::move(row));
            }
            const auto term = detail::multiply(m[0][c], determinant(minor));
            d = c % 2 ? detail::subtract(d, term) : detail::add(d, term);
        }
        return d;
    }
};

struct Candidate {
    Rational lo, hi;
    Point min, max;
    bool exact = false;
};

std::vector<Candidate> candidates(const Segment &s, const Polynomial &f, const Rational &tolerance) {
    std::vector<Candidate> out;
    const auto r = detail::roots01(f, tolerance);
    for (const auto &t : r.exact) {
        const Point p = evaluate(s, t);
        out.push_back({t, t, p, p, true});
    }
    for (const auto &[lo, hi] : r.enclosed) {
        const auto piece = subsegment(s, lo, hi);
        Candidate c{lo, hi, piece[0], piece[0], false};
        for (const auto &p : piece) {
            c.min = {std::min(c.min.x, p.x), std::min(c.min.y, p.y)};
            c.max = {std::max(c.max.x, p.x), std::max(c.max.y, p.y)};
        }
        out.push_back(c);
    }
    return out;
}

bool overlap(const Candidate &a, const Candidate &b) {
    return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y;
}

// Parameters in [0,1] at which a segment passes through a rational point.
std::vector<Rational> invert(const Segment &s, const Point &p) {
    auto g = detail::gcd(detail::subtract(detail::from_bezier(coordinates(s, &Point::x)), {p.x}),
                         detail::subtract(detail::from_bezier(coordinates(s, &Point::y)), {p.y}));
    if (g.size() == 1)
        return {};
    return detail::roots01(g, Rational(1, 2)).exact;
}

} // namespace

IntersectionSet intersections(const Segment &a, const Segment &b, const Rational &tolerance) {
    if (a.size() < 2 || a.size() > 4 || b.size() < 2 || b.size() > 4)
        throw std::invalid_argument("Expected a line, quadratic or cubic segment");
    if (tolerance <= 0)
        throw std::invalid_argument("Intersection tolerance must be positive");
    IntersectionSet result;
    const Implicit fa(a), fb(b);
    const auto xa = detail::from_bezier(coordinates(a, &Point::x)), ya = detail::from_bezier(coordinates(a, &Point::y));
    const auto xb = detail::from_bezier(coordinates(b, &Point::x)), yb = detail::from_bezier(coordinates(b, &Point::y));
    const auto on_a = fa.on(xb, yb); // zero where b meets the curve of a
    const auto on_b = fb.on(xa, ya);

    if (detail::is_zero(on_a) || detail::is_zero(on_b)) {
        // One algebraic curve. Map the ends of each segment onto the other.
        std::vector<std::pair<Rational, Rational>> ends;
        for (const Rational &t : {Rational(0), Rational(1)}) {
            for (const auto &u : invert(b, evaluate(a, t)))
                ends.push_back({t, u});
            for (const auto &u : invert(a, evaluate(b, t)))
                ends.push_back({u, t});
        }
        std::sort(ends.begin(), ends.end());
        ends.erase(std::unique(ends.begin(), ends.end()), ends.end());
        // Two shared parameters on a mean a shared piece of curve between them.
        result.coincident = ends.size() >= 2 && ends.front().first != ends.back().first;
        for (const auto &[ta, tb] : ends) {
            const Point p = evaluate(a, ta);
            result.points.push_back({ta, ta, tb, tb, p, p, true});
        }
        if (result.coincident)
            result.points.erase(std::remove_if(result.points.begin(), result.points.end(),
                                               [](const Intersection &i) {
                                                   return i.ta_lower != 0 && i.ta_lower != 1 && i.tb_lower != 0 &&
                                                          i.tb_lower != 1;
                                               }),
                                result.points.end());
        return result;
    }

    // Pair the roots found from both sides. A root without a partner lies on
    // the extension of the other curve beyond its segment. Refine until the
    // pairing is one to one, or keep every overlapping pair at the limit.
    Rational tol = tolerance;
    for (int round = 0;; ++round) {
        const auto ca = candidates(a, on_b, tol), cb = candidates(b, on_a, tol);
        std::vector<std::pair<std::size_t, std::size_t>> pairs;
        std::vector<int> used_a(ca.size()), used_b(cb.size());
        for (std::size_t i = 0; i < ca.size(); ++i)
            for (std::size_t j = 0; j < cb.size(); ++j)
                if (overlap(ca[i], cb[j]) && (!ca[i].exact || !cb[j].exact || ca[i].min == cb[j].min)) {
                    pairs.push_back({i, j});
                    ++used_a[i];
                    ++used_b[j];
                }
        const bool unique = std::all_of(used_a.begin(), used_a.end(), [](int u) { return u <= 1; }) &&
                            std::all_of(used_b.begin(), used_b.end(), [](int u) { return u <= 1; });
        if (unique || round == 24) {
            for (const auto &[i, j] : pairs) {
                const auto &p = ca[i], &q = cb[j];
                Intersection x{p.lo, p.hi, q.lo, q.hi, {}, {}, p.exact && q.exact};
                x.lower = {std::max(p.min.x, q.min.x), std::max(p.min.y, q.min.y)};
                x.upper = {std::min(p.max.x, q.max.x), std::min(p.max.y, q.max.y)};
                result.points.push_back(x);
            }
            break;
        }
        tol /= 16;
    }
    std::sort(result.points.begin(), result.points.end(),
              [](const Intersection &x, const Intersection &y) { return x.ta_lower < y.ta_lower; });
    return result;
}

} // namespace glyphometry
