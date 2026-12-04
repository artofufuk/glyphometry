#include <glyphometry/glyph_math.hpp>
#include "polynomial.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>
#include <stdexcept>

namespace glyphometry {
namespace {

using boost::multiprecision::cpp_int;

void require_segment(const Segment &s) {
    if (s.size() < 2 || s.size() > 4)
        throw std::invalid_argument("Expected a line, quadratic or cubic segment");
}

Point minus(const Point &a, const Point &b) { return {a.x - b.x, a.y - b.y}; }
Rational cross(const Point &a, const Point &b) { return a.x * b.y - a.y * b.x; }
Rational dot(const Point &a, const Point &b) { return a.x * b.x + a.y * b.y; }
Rational norm2(const Point &a) { return dot(a, a); }
bool zero(const Point &a) { return a.x == 0 && a.y == 0; }

// Rational bounds of sqrt(v) with error below 2^-bits.
LengthInterval root(const Rational &v, unsigned bits = 64) {
    if (v == 0)
        return {0, 0};
    const cpp_int p = numerator(v), q = denominator(v);
    const cpp_int scale = cpp_int(1) << bits;
    // sqrt(p/q) = sqrt(p q) / q, scaled by 2^bits.
    const cpp_int s = boost::multiprecision::sqrt(p * q * scale * scale);
    const Rational lower(s, q * scale);
    if (s * s == p * q * scale * scale)
        return {lower, lower};
    return {lower, Rational(s + 1, q * scale)};
}

std::vector<Rational> coordinates(const Segment &s, Rational Point::*a) {
    std::vector<Rational> c;
    for (const auto &p : s)
        c.push_back(p.*a);
    return c;
}

int sign(const Rational &v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

detail::Polynomial product(const detail::Polynomial &a, const detail::Polynomial &b) {
    detail::Polynomial c(a.size() + b.size() - 1, 0);
    for (std::size_t i = 0; i < a.size(); ++i)
        for (std::size_t j = 0; j < b.size(); ++j)
            c[i + j] += a[i] * b[j];
    detail::trim(c);
    return c;
}

detail::Polynomial difference(detail::Polynomial a, const detail::Polynomial &b) {
    a.resize(std::max(a.size(), b.size()), 0);
    for (std::size_t i = 0; i < b.size(); ++i)
        a[i] -= b[i];
    detail::trim(a);
    return a;
}

bool zero_polynomial(const detail::Polynomial &p) { return p.size() == 1 && p[0] == 0; }

// The sign of p just after t when after is true, otherwise just before.
int side_sign(detail::Polynomial p, const Rational &t, bool after) {
    for (int order = 0; !zero_polynomial(p); ++order) {
        const int s = sign(detail::evaluate(p, t));
        if (s != 0)
            return after || order % 2 == 0 ? s : -s;
        p = detail::derivative(p);
    }
    return 0;
}

// Roots of p in (0,1) where p changes sign.
Roots sign_changes(const detail::Polynomial &p, const Rational &tolerance) {
    Roots r;
    if (zero_polynomial(p))
        return r;
    const auto found = detail::roots01(p, tolerance);
    for (const auto &t : found.exact)
        if (t > 0 && t < 1 && side_sign(p, t, false) != side_sign(p, t, true))
            r.exact.push_back(t);
    for (const auto &i : found.enclosed)
        if (sign(detail::evaluate(p, i[0])) != sign(detail::evaluate(p, i[1])))
            r.enclosed.push_back(i);
    return r;
}

void merge(Roots &into, Roots from) {
    into.exact.insert(into.exact.end(), from.exact.begin(), from.exact.end());
    into.enclosed.insert(into.enclosed.end(), from.enclosed.begin(), from.enclosed.end());
    std::sort(into.exact.begin(), into.exact.end());
    into.exact.erase(std::unique(into.exact.begin(), into.exact.end()), into.exact.end());
    std::sort(into.enclosed.begin(), into.enclosed.end());
}

// Splits a segment at sorted parameters in (0,1).
std::vector<Segment> cut(const Segment &s, const std::vector<Rational> &at) {
    std::vector<Segment> pieces;
    Segment rest = s;
    Rational done = 0;
    for (const auto &t : at) {
        auto [left, right] = split(rest, (t - done) / (1 - done));
        pieces.push_back(std::move(left));
        rest = std::move(right);
        done = t;
    }
    pieces.push_back(std::move(rest));
    return pieces;
}

void length(const Segment &s, const Rational &budget, unsigned depth, LengthInterval &sum) {
    const auto chord = root(norm2(minus(s.back(), s.front())));
    LengthInterval polygon{0, 0};
    for (std::size_t i = 0; i + 1 < s.size(); ++i) {
        const auto r = root(norm2(minus(s[i + 1], s[i])));
        polygon.lower += r.lower;
        polygon.upper += r.upper;
    }
    if (s.size() == 2 || polygon.upper - chord.lower <= budget || depth >= 24) {
        sum.lower += chord.lower;
        sum.upper += s.size() == 2 ? chord.upper : polygon.upper;
        return;
    }
    const auto [l, r] = split(s, Rational(1, 2));
    length(l, budget / 2, depth + 1, sum);
    length(r, budget / 2, depth + 1, sum);
}

Point midpoint(const Point &a, const Point &b) { return {(a.x + b.x) / 2, (a.y + b.y) / 2}; }

} // namespace

std::optional<bool> contains(const Outline &outline, const Point &point) {
    const auto w = winding_at(outline, point);
    if (!w)
        return std::nullopt;
    return *w != 0;
}

double Curvature::value() const {
    const double s = speed2.convert_to<double>();
    return cross.convert_to<double>() / (s * std::sqrt(s));
}

Curvature curvature(const Segment &s, const Rational &t) {
    require_segment(s);
    if (t < 0 || t > 1)
        throw std::invalid_argument("Bezier parameter outside its range");
    const auto x = detail::from_bezier(coordinates(s, &Point::x)), y = detail::from_bezier(coordinates(s, &Point::y));
    const auto dx = detail::derivative(x), dy = detail::derivative(y);
    const auto ddx = detail::derivative(dx), ddy = detail::derivative(dy);
    const Rational vx = detail::evaluate(dx, t), vy = detail::evaluate(dy, t);
    return {vx * detail::evaluate(ddy, t) - vy * detail::evaluate(ddx, t), vx * vx + vy * vy};
}

std::vector<Join> joins(const Contour &c) {
    std::vector<Join> result;
    for (std::size_t i = 0; i < c.size(); ++i) {
        const auto &a = c[i], &b = c[(i + 1) % c.size()];
        require_segment(a);
        require_segment(b);
        Point in{}, out{};
        for (std::size_t k = a.size() - 1; k-- > 0 && zero(in);)
            in = minus(a.back(), a[k]);
        for (std::size_t k = 1; k < b.size() && zero(out); ++k)
            out = minus(b[k], b.front());
        if (zero(in) || zero(out) || cross(in, out) != 0) {
            result.push_back(Join::corner);
            continue;
        }
        if (dot(in, out) < 0) {
            result.push_back(Join::cusp);
            continue;
        }
        // Equal signed curvature: same sign and ca^2 sb^3 = cb^2 sa^3.
        const auto ka = curvature(a, 1), kb = curvature(b, 0);
        const bool g2 = ka.speed2 != 0 && kb.speed2 != 0 && sign(ka.cross) == sign(kb.cross) &&
                        ka.cross * ka.cross * kb.speed2 * kb.speed2 * kb.speed2 ==
                            kb.cross * kb.cross * ka.speed2 * ka.speed2 * ka.speed2;
        result.push_back(g2 ? Join::curvature_continuous : Join::smooth);
    }
    return result;
}

Roots extrema(const Segment &s, const Rational &tolerance) {
    require_segment(s);
    Roots r;
    for (const auto axis : {&Point::x, &Point::y})
        merge(r, sign_changes(detail::derivative(detail::from_bezier(coordinates(s, axis))), tolerance));
    return r;
}

Roots inflections(const Segment &s, const Rational &tolerance) {
    require_segment(s);
    const auto dx = detail::derivative(detail::from_bezier(coordinates(s, &Point::x)));
    const auto dy = detail::derivative(detail::from_bezier(coordinates(s, &Point::y)));
    const auto c = difference(product(dx, detail::derivative(dy)), product(dy, detail::derivative(dx)));
    return sign_changes(c, tolerance);
}

ExtremaSplit with_extrema(const Contour &c) {
    ExtremaSplit r;
    for (const auto &s : c) {
        const auto e = extrema(s);
        r.unresolved += e.enclosed.size();
        r.added += e.exact.size();
        for (auto &piece : cut(s, e.exact))
            r.contour.push_back(std::move(piece));
    }
    return r;
}

std::vector<Crossing> crossings(const Outline &o, const Rational &y, const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Crossing tolerance must be positive");
    std::vector<Crossing> out;
    for (std::size_t ci = 0; ci < o.contours.size(); ++ci) {
        const auto &c = o.contours[ci];
        const std::size_t n = c.size();
        std::vector<std::vector<Rational>> f(n);
        std::vector<bool> on(n);
        for (std::size_t i = 0; i < n; ++i) {
            require_segment(c[i]);
            for (const auto &p : c[i])
                f[i].push_back(p.y - y);
            on[i] = std::all_of(f[i].begin(), f[i].end(), [](const Rational &v) { return v == 0; });
        }
        if (std::all_of(on.begin(), on.end(), [](bool b) { return b; }))
            continue;
        const auto first_sign = [&](std::size_t i) {
            for (const auto &v : f[i])
                if (v != 0)
                    return sign(v);
            return 0;
        };
        const auto last_sign = [&](std::size_t i) {
            for (auto it = f[i].rbegin(); it != f[i].rend(); ++it)
                if (*it != 0)
                    return sign(*it);
            return 0;
        };
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t prev = (i + n - 1) % n;
            // A node on the line, or the start of a run lying on it.
            if (f[i].front() == 0 && !on[prev]) {
                std::size_t next = i;
                while (on[next])
                    next = (next + 1) % n;
                const int before = last_sign(prev), after = first_sign(next);
                const Rational x = c[i].front().x;
                out.push_back({ci, i, 0, 0, x, x, (after - before) / 2});
            }
            if (on[i])
                continue;
            const auto p = detail::from_bezier(f[i]);
            const auto r = detail::roots01(p, tolerance);
            for (const auto &t : r.exact) {
                if (t <= 0 || t >= 1)
                    continue;
                const Rational x = evaluate(c[i], t).x;
                out.push_back({ci, i, t, t, x, x, (side_sign(p, t, true) - side_sign(p, t, false)) / 2});
            }
            for (const auto &[lo, hi] : r.enclosed) {
                const auto piece = coordinates(subsegment(c[i], lo, hi), &Point::x);
                const auto [mn, mx] = std::minmax_element(piece.begin(), piece.end());
                const int d = (sign(detail::evaluate(p, hi)) - sign(detail::evaluate(p, lo))) / 2;
                out.push_back({ci, i, lo, hi, *mn, *mx, d});
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const Crossing &a, const Crossing &b) {
        return a.x_lower < b.x_lower || (a.x_lower == b.x_lower && a.x_upper < b.x_upper);
    });
    return out;
}

std::optional<Nearest> nearest(const Outline &o, const Point &q, const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Nearest point tolerance must be positive");
    struct Piece {
        Rational lower;
        std::size_t contour, segment;
        Rational lo, hi;
        Segment controls;
    };
    // Squared distance from q to segment ab, and the parameter of the closest point.
    const auto to_chord = [&](const Point &a, const Point &b) {
        const Point d = minus(b, a);
        const Rational len = norm2(d);
        Rational t = len == 0 ? Rational(0) : dot(minus(q, a), d) / len;
        t = std::clamp(t, Rational(0), Rational(1));
        const Point p{a.x + d.x * t, a.y + d.y * t};
        return std::pair{norm2(minus(q, p)), t};
    };
    // A lower bound for a piece: the squared distance from q to the convex
    // hull of its controls. The hull is covered by the triangles of control
    // triples, and its boundary by the chords between control pairs.
    const auto hull_distance2 = [&](const Segment &s) {
        for (std::size_t i = 0; i < s.size(); ++i)
            for (std::size_t j = i + 1; j < s.size(); ++j)
                for (std::size_t k = j + 1; k < s.size(); ++k) {
                    const Rational a = cross(minus(s[j], s[i]), minus(q, s[i]));
                    const Rational b = cross(minus(s[k], s[j]), minus(q, s[j]));
                    const Rational c = cross(minus(s[i], s[k]), minus(q, s[k]));
                    if ((a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0))
                        return Rational(0);
                }
        Rational best = norm2(minus(q, s[0]));
        for (std::size_t i = 0; i < s.size(); ++i)
            for (std::size_t j = i + 1; j < s.size(); ++j)
                best = std::min(best, to_chord(s[i], s[j]).first);
        return best;
    };
    const auto later = [](const Piece &a, const Piece &b) { return a.lower > b.lower; };
    std::vector<Piece> heap;
    std::optional<Nearest> best;
    const auto offer = [&](std::size_t ci, std::size_t si, const Rational &t, const Point &p) {
        const Rational d = norm2(minus(p, q));
        if (!best || d < best->distance2_upper)
            best = Nearest{ci, si, t, p, 0, d};
    };
    for (std::size_t ci = 0; ci < o.contours.size(); ++ci)
        for (std::size_t si = 0; si < o.contours[ci].size(); ++si) {
            const auto &s = o.contours[ci][si];
            require_segment(s);
            offer(ci, si, 0, s.front());
            offer(ci, si, 1, s.back());
            if (s.size() == 2) {
                // A line is settled by its exact projection.
                const auto t = to_chord(s[0], s[1]).second;
                offer(ci, si, t, evaluate(s, t));
                continue;
            }
            heap.push_back({hull_distance2(s), ci, si, 0, 1, s});
            std::push_heap(heap.begin(), heap.end(), later);
        }
    if (!best)
        return std::nullopt;
    const Rational slack = tolerance * tolerance;
    for (std::size_t steps = 0; !heap.empty() && steps < 100000 && heap.size() < 50000; ++steps) {
        std::pop_heap(heap.begin(), heap.end(), later);
        Piece p = std::move(heap.back());
        heap.pop_back();
        // Every remaining piece is at least p.lower away, and
        // sqrt(U) - sqrt(L) <= sqrt(U - L) <= tolerance.
        if (best->distance2_upper - p.lower <= slack) {
            best->distance2_lower = std::min(p.lower, best->distance2_upper);
            return best;
        }
        const Rational mid = (p.lo + p.hi) / 2;
        auto [l, r] = split(p.controls, Rational(1, 2));
        offer(p.contour, p.segment, mid, l.back());
        for (auto &[seg, lo, hi] : {std::tuple{l, p.lo, mid}, std::tuple{r, mid, p.hi}}) {
            const Rational lower = hull_distance2(seg);
            if (lower < best->distance2_upper) {
                heap.push_back({lower, p.contour, p.segment, lo, hi, seg});
                std::push_heap(heap.begin(), heap.end(), later);
            }
        }
    }
    // Budget reached or nothing left: every remaining piece is at least as
    // far as the smallest lower bound, so the interval stays valid.
    best->distance2_lower = heap.empty() ? best->distance2_upper : std::min(best->distance2_upper, heap.front().lower);
    return best;
}

LengthInterval arc_length(const Segment &s, const Rational &tolerance) {
    require_segment(s);
    if (tolerance <= 0)
        throw std::invalid_argument("Length tolerance must be positive");
    LengthInterval sum;
    // Square root rounding adds at most 2^-64 per term, far below the budget.
    length(s, tolerance / 2, 0, sum);
    return sum;
}

LengthInterval arc_length(const Outline &o, const Rational &tolerance) {
    std::size_t n = 0;
    for (const auto &c : o.contours)
        n += c.size();
    LengthInterval sum;
    for (const auto &c : o.contours)
        for (const auto &s : c) {
            const auto l = arc_length(s, tolerance / n);
            sum.lower += l.lower;
            sum.upper += l.upper;
        }
    return sum;
}

std::optional<Contour> to_quadratics(const Contour &c, const Rational &tolerance, unsigned max_pieces) {
    if (tolerance <= 0)
        throw std::invalid_argument("Approximation tolerance must be positive");
    Contour r;
    for (const auto &s : c) {
        require_segment(s);
        if (s.size() < 4) {
            r.push_back(s);
            continue;
        }
        // Third difference; a piece of 1/n of the range has D / n^3.
        const Point d{s[3].x - 3 * s[2].x + 3 * s[1].x - s[0].x, s[3].y - 3 * s[2].y + 3 * s[1].y - s[0].y};
        // (sqrt(3)/36)^2 = 1/432.
        const Rational need = norm2(d) / 432, allowed = tolerance * tolerance;
        unsigned n = 1;
        while (need > allowed * Rational(cpp_int(n) * n * n * n * n * n)) {
            if (++n > max_pieces)
                return std::nullopt;
        }
        std::vector<Rational> at;
        for (unsigned k = 1; k < n; ++k)
            at.emplace_back(k, n);
        for (const auto &p : cut(s, at)) {
            const Point control{(3 * p[1].x + 3 * p[2].x - p[0].x - p[3].x) / 4,
                                (3 * p[1].y + 3 * p[2].y - p[0].y - p[3].y) / 4};
            r.push_back({p[0], control, p[3]});
        }
    }
    return r;
}

std::optional<Outline> to_quadratics(const Outline &o, const Rational &tolerance, unsigned max_pieces) {
    Outline r = o;
    for (auto &c : r.contours) {
        auto q = to_quadratics(c, tolerance, max_pieces);
        if (!q)
            return std::nullopt;
        c = std::move(*q);
    }
    return r;
}

std::vector<OutlinePoint> truetype_points(const Contour &c) {
    std::vector<OutlinePoint> points;
    for (std::size_t i = 0; i < c.size(); ++i) {
        const auto &s = c[i];
        if (s.size() == 4)
            throw std::invalid_argument("Truetype points need lines and quadratics");
        require_segment(s);
        const auto &prev = c[(i + c.size() - 1) % c.size()];
        const bool implied = i > 0 && prev.size() == 3 && s.size() == 3 && s.front() == midpoint(prev[1], s[1]);
        if (!implied)
            points.push_back({s.front(), true});
        if (s.size() == 3)
            points.push_back({s[1], false});
    }
    return points;
}

Contour from_truetype_points(const std::vector<OutlinePoint> &points) {
    Contour c;
    if (points.empty())
        return c;
    if (!points.front().on_curve)
        throw std::invalid_argument("The first truetype point must be on the curve");
    Point current = points.front().point;
    std::optional<Point> control;
    const auto step = [&](const OutlinePoint &p) {
        if (p.on_curve) {
            if (control)
                c.push_back({current, *control, p.point});
            else if (p.point != current)
                c.push_back({current, p.point});
            current = p.point;
            control.reset();
            return;
        }
        if (control) {
            const Point mid = midpoint(*control, p.point);
            c.push_back({current, *control, mid});
            current = mid;
        }
        control = p.point;
    };
    for (std::size_t i = 1; i < points.size(); ++i)
        step(points[i]);
    step(points.front());
    return c;
}

} // namespace glyphometry
