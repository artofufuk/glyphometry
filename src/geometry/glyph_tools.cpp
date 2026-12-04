#include <glyphometry/glyph_math.hpp>

#include <algorithm>
#include <array>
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

// Power coefficients of the derivative of one axis.
std::vector<Rational> derivative(const Segment &s, Rational Point::*a) {
    if (s.size() == 2)
        return {s[1].*a - s[0].*a};
    if (s.size() == 3)
        return {2 * (s[1].*a - s[0].*a), 2 * (s[2].*a - 2 * (s[1].*a) + s[0].*a)};
    const Rational d0 = s[1].*a - s[0].*a, d1 = s[2].*a - s[1].*a, d2 = s[3].*a - s[2].*a;
    return {3 * d0, 6 * (d1 - d0), 3 * (d0 - 2 * d1 + d2)};
}

Rational value(const std::vector<Rational> &f, const Rational &t) {
    Rational v = 0;
    for (std::size_t i = f.size(); i-- > 0;)
        v = v * t + f[i];
    return v;
}

// Interior roots of the derivative where its sign changes.
void axis_extrema(const std::vector<Rational> &f, Extrema &out) {
    const auto inside = [](const Rational &t) { return t > 0 && t < 1; };
    const Rational a = f.size() > 2 ? f[2] : Rational(0), b = f.size() > 1 ? f[1] : Rational(0), c = f[0];
    if (a == 0) {
        if (b != 0 && inside(-c / b))
            out.parameters.push_back(-c / b);
        return;
    }
    const Rational disc = b * b - 4 * a * c;
    if (disc <= 0)
        return; // no root, or a double root where the sign does not change
    const auto r = root(disc);
    if (r.lower == r.upper) {
        for (const Rational &t : std::array<Rational, 2>{(-b - r.lower) / (2 * a), (-b + r.lower) / (2 * a)})
            if (inside(t))
                out.parameters.push_back(t);
        return;
    }
    std::vector<Rational> cuts{0};
    if (inside(-b / (2 * a)))
        cuts.push_back(-b / (2 * a));
    cuts.push_back(1);
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
        const Rational lo = value(f, cuts[i]), hi = value(f, cuts[i + 1]);
        if ((lo < 0 && hi > 0) || (lo > 0 && hi < 0))
            ++out.irrational;
    }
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
        if (zero(in) || zero(out) || cross(in, out) != 0)
            result.push_back(Join::corner);
        else
            result.push_back(dot(in, out) > 0 ? Join::smooth : Join::cusp);
    }
    return result;
}

Extrema extrema(const Segment &s) {
    require_segment(s);
    Extrema e;
    if (s.size() == 2)
        return e;
    axis_extrema(derivative(s, &Point::x), e);
    axis_extrema(derivative(s, &Point::y), e);
    std::sort(e.parameters.begin(), e.parameters.end());
    e.parameters.erase(std::unique(e.parameters.begin(), e.parameters.end()), e.parameters.end());
    return e;
}

ExtremaSplit with_extrema(const Contour &c) {
    ExtremaSplit r;
    for (const auto &s : c) {
        const auto e = extrema(s);
        r.unresolved += e.irrational;
        r.added += e.parameters.size();
        for (auto &piece : cut(s, e.parameters))
            r.contour.push_back(std::move(piece));
    }
    return r;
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
