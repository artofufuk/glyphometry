// Exact self-intersection of a single cubic. Writing B(s) = a s^3 + b s^2 +
// c s + d, a double point B(s) = B(u) with s != u satisfies
//   (B(s) - B(u)) / (s - u) = a (S^2 - P) + b S + c = 0,  S = s + u, P = s u.
// Crossing with a removes P and leaves a linear equation for S, after which
// P follows, and s, u are the roots of z^2 - S z + P. Only the final square
// root can be irrational.

#include <glyphometry/glyph_math.hpp>

#include <boost/multiprecision/cpp_int.hpp>

#include <algorithm>
#include <stdexcept>

namespace glyphometry {
namespace {

using boost::multiprecision::cpp_int;

Rational cross(const Point &p, const Point &q) { return p.x * q.y - p.y * q.x; }
Rational dot(const Point &p, const Point &q) { return p.x * q.x + p.y * q.y; }

std::optional<Rational> exact_sqrt(const Rational &v) {
    const cpp_int n = boost::multiprecision::numerator(v), d = boost::multiprecision::denominator(v);
    const cpp_int rn = boost::multiprecision::sqrt(n), rd = boost::multiprecision::sqrt(d);
    if (rn * rn != n || rd * rd != d)
        return std::nullopt;
    return Rational(rn) / Rational(rd);
}

} // namespace

const char *name(SelfIntersection::Kind kind) {
    switch (kind) {
    case SelfIntersection::Kind::none: return "none";
    case SelfIntersection::Kind::loop: return "loop";
    case SelfIntersection::Kind::cusp: return "cusp";
    case SelfIntersection::Kind::collinear: return "collinear";
    }
    return "unknown";
}

SelfIntersection self_intersection(const Segment &segment, const Rational &tolerance) {
    if (segment.size() < 2 || segment.size() > 4)
        throw std::invalid_argument("Expected a line, quadratic or cubic segment");
    if (tolerance <= 0)
        throw std::invalid_argument("Expected a positive tolerance");
    SelfIntersection r;
    if (segment.size() < 4)
        return r; // lines and parabolic arcs never cross themselves
    const auto &p = segment;
    // Power coefficients of the cubic.
    const Point a{p[3].x - 3 * p[2].x + 3 * p[1].x - p[0].x, p[3].y - 3 * p[2].y + 3 * p[1].y - p[0].y};
    const Point b{3 * (p[2].x - 2 * p[1].x + p[0].x), 3 * (p[2].y - 2 * p[1].y + p[0].y)};
    const Point c{3 * (p[1].x - p[0].x), 3 * (p[1].y - p[0].y)};
    const Rational ab = cross(a, b);
    if (ab == 0) {
        // a = 0 is a quadratic in disguise. Otherwise a and b are parallel and
        // a double point needs a x c = 0 too, which makes every control lie on
        // one line: the curve may run back over itself.
        if (a != Point{} && cross(a, c) == 0)
            r.kind = SelfIntersection::Kind::collinear;
        return r;
    }
    const Rational sum = -cross(a, c) / ab;
    const Rational lambda = dot({b.x * sum + c.x, b.y * sum + c.y}, a) / dot(a, a);
    const Rational product = sum * sum + lambda;
    const Rational disc = sum * sum - 4 * product;
    if (disc < 0)
        return r;
    if (disc == 0) {
        const Rational s = sum / 2;
        if (s >= 0 && s <= 1) {
            r.kind = SelfIntersection::Kind::cusp;
            r.s = {s, s};
            r.u = {s, s};
            r.exact = true;
            r.lower = r.upper = evaluate(segment, s);
        }
        return r;
    }
    // s = (sum - root) / 2 < u = (sum + root) / 2.
    if (const auto root = exact_sqrt(disc)) {
        const Rational s = (sum - *root) / 2, u = (sum + *root) / 2;
        if (s >= 0 && u <= 1) {
            r.kind = SelfIntersection::Kind::loop;
            r.s = {s, s};
            r.u = {u, u};
            r.exact = true;
            r.lower = r.upper = evaluate(segment, s);
        }
        return r;
    }
    // Enclose the irrational root until both parameters are decided against
    // 0 and 1, which happens since those are rational, and are narrow enough.
    Rational lo = 0, hi = 1;
    while (hi * hi < disc)
        hi *= 2;
    while (true) {
        const Rational slo = (sum - hi) / 2, shi = (sum - lo) / 2;
        const Rational ulo = (sum + lo) / 2, uhi = (sum + hi) / 2;
        if (shi < 0 || ulo > 1)
            return r; // the double point lies outside the segment
        const bool decided = lo > 0 && slo > 0 && uhi < 1;
        if (decided && (hi - lo) / 2 <= tolerance) {
            r.kind = SelfIntersection::Kind::loop;
            r.s = {slo, shi};
            r.u = {ulo, uhi};
            // Box of the point from the control hulls of both short pieces.
            const auto box = [&](const Rational &t0, const Rational &t1) {
                const auto piece = subsegment(segment, t0, t1);
                Point mn = piece[0], mx = piece[0];
                for (const auto &q : piece) {
                    mn = {std::min(mn.x, q.x), std::min(mn.y, q.y)};
                    mx = {std::max(mx.x, q.x), std::max(mx.y, q.y)};
                }
                return std::pair{mn, mx};
            };
            const auto [smin, smax] = box(slo, shi);
            const auto [umin, umax] = box(ulo, uhi);
            r.lower = {std::max(smin.x, umin.x), std::max(smin.y, umin.y)};
            r.upper = {std::min(smax.x, umax.x), std::min(smax.y, umax.y)};
            return r;
        }
        const Rational mid = (lo + hi) / 2;
        (mid * mid < disc ? lo : hi) = mid;
    }
}

} // namespace glyphometry
