#include <glyphometry/measure.hpp>
#include <glyphometry/glyph_math.hpp>
#include "polynomial.hpp"

#include <algorithm>
#include <stdexcept>

namespace glyphometry {
namespace {

Rational cross(const Point &a, const Point &b) { return a.x * b.y - a.y * b.x; }
Rational dot(const Point &a, const Point &b) { return a.x * b.x + a.y * b.y; }
Point minus(const Point &a, const Point &b) { return {a.x - b.x, a.y - b.y}; }

// One piece of a contour. at_start and at_end mark the ends that are shared
// with the neighbouring pieces of the refined contour.
struct Piece {
    Segment controls;
    bool at_start = true, at_end = true;
};

std::pair<Piece, Piece> halve(const Piece &p) {
    Segment row = p.controls, left{row.front()}, right{row.back()};
    while (row.size() > 1) {
        for (std::size_t i = 0; i + 1 < row.size(); ++i)
            row[i] = {(row[i].x + row[i + 1].x) / 2, (row[i].y + row[i + 1].y) / 2};
        row.pop_back();
        left.push_back(row.front());
        right.push_back(row.back());
    }
    std::reverse(right.begin(), right.end());
    return {{left, p.at_start, false}, {right, false, p.at_end}};
}

// The curve is injective when every nonzero hodograph control lies in one
// open half plane with normal n: the derivative is a combination of these
// controls with weights that are positive inside (0,1), so the projection on
// n is strictly increasing. A zero control, as when a handle sits on its node,
// only drops a term and is ignored. Equivalently, the origin is outside the
// convex hull of the nonzero differences.
bool monotone(const Segment &s) {
    std::vector<Point> d;
    for (std::size_t i = 0; i + 1 < s.size(); ++i) {
        const Point v = minus(s[i + 1], s[i]);
        if (v.x != 0 || v.y != 0)
            d.push_back(v);
    }
    if (d.empty())
        return false;
    for (std::size_t i = 0; i < d.size(); ++i)
        for (std::size_t j = i + 1; j < d.size(); ++j)
            if (cross(d[i], d[j]) == 0 && dot(d[i], d[j]) < 0)
                return false;
    if (d.size() == 3) {
        const auto a = cross(d[0], d[1]), b = cross(d[1], d[2]), c = cross(d[2], d[0]);
        if ((a > 0 && b > 0 && c > 0) || (a < 0 && b < 0 && c < 0))
            return false;
    }
    return true;
}

struct Box {
    Rational x0, y0, x1, y1;
};

Box box(const Segment &s) {
    Box b{s[0].x, s[0].y, s[0].x, s[0].y};
    for (const auto &p : s) {
        b.x0 = std::min(b.x0, p.x);
        b.y0 = std::min(b.y0, p.y);
        b.x1 = std::max(b.x1, p.x);
        b.y1 = std::max(b.y1, p.y);
    }
    return b;
}

bool apart(const Box &a, const Box &b) { return a.x1 < b.x0 || b.x1 < a.x0 || a.y1 < b.y0 || b.y1 < a.y0; }

// Both pieces lie in the cones at P spanned by their controls. A line through
// P that holds one cone in its closed upper half plane and the other in its
// closed lower half plane, where any rays on the line itself point in
// opposite directions, leaves P as the only common point. This covers a
// straight continuation, whose two rays lie on the line.
bool cones_apart(const std::vector<Point> &a, const std::vector<Point> &b) {
    if (a.empty() || b.empty())
        return false;
    const auto split = [](const std::vector<Point> &up, const std::vector<Point> &down, const Point &v, int sign) {
        for (const auto &u : up) {
            const auto c = cross(v, u) * sign;
            if (c < 0 || (c == 0 && dot(v, u) <= 0))
                return false;
        }
        for (const auto &u : down) {
            const auto c = cross(v, u) * sign;
            if (c > 0 || (c == 0 && dot(v, u) >= 0))
                return false;
        }
        return true;
    };
    for (const auto *set : {&a, &b})
        for (const auto &v : *set)
            for (int sign : {1, -1}) {
                // v as the line direction, and its reverse, so either cone may
                // own the rays along it.
                const Point w{-v.x, -v.y};
                if (split(a, b, v, sign) || split(b, a, v, sign) || split(a, b, w, sign) || split(b, a, w, sign))
                    return true;
            }
    return false;
}

// A finer test at a joint, for a cusp or a shared tangent where the hulls
// overlap along the tangent line. The signed distance from the line through P
// with direction v is a polynomial on each piece. If it vanishes only at the
// end at P and is positive on one piece and negative on the other, the pieces
// lie in opposite open half planes apart from P.
bool strictly_beside(const Segment &s, const Point &apex, bool apex_at_start, const Point &v, int sign) {
    std::vector<Rational> c;
    for (const auto &p : s)
        c.push_back(sign * cross(v, minus(p, apex)));
    const auto f = detail::from_bezier(c);
    if (detail::is_zero(f))
        return false;
    const auto r = detail::roots01(f, Rational(1, 2));
    const Rational end = apex_at_start ? 0 : 1;
    if (!r.enclosed.empty() || std::any_of(r.exact.begin(), r.exact.end(), [&](const Rational &t) { return t != end; }))
        return false;
    return detail::evaluate(f, Rational(1, 2)) > 0;
}

bool sides_apart(const Segment &a, bool a_starts, const Segment &b, bool b_starts, const Point &apex) {
    std::vector<Point> directions;
    for (const auto *s : {&a, &b})
        for (const auto &p : *s)
            if (p != apex)
                directions.push_back(minus(p, apex));
    for (const auto &v : directions)
        for (int sign : {1, -1})
            if (strictly_beside(a, apex, a_starts, v, sign) && strictly_beside(b, apex, b_starts, v, -sign))
                return true;
    return false;
}

// The most general joint test: every common point of two segments is a root
// of both resultant polynomials, so when the only common point found is the
// exact joint, there is no other.
bool only_meet_at(const Segment &a, const Segment &b, const Point &apex) {
    const auto x = intersections(a, b);
    return !x.coincident && std::all_of(x.points.begin(), x.points.end(), [&](const Intersection &i) {
        return i.exact && i.lower == apex;
    });
}

std::vector<Point> rays(const Segment &s, const Point &apex) {
    std::vector<Point> r;
    for (const auto &p : s)
        if (p != apex)
            r.push_back(minus(p, apex));
    return r;
}

class Separation {
    unsigned max_depth_;

public:
    explicit Separation(unsigned depth) : max_depth_(depth) {}

    // forward: the end of a meets the start of b. backward: the end of b meets
    // the start of a. Both hold for the two pieces of a two-piece contour.
    bool apart_pieces(const Piece &a, const Piece &b, bool forward, bool backward, unsigned depth) const {
        forward = forward && a.at_end && b.at_start;
        backward = backward && b.at_end && a.at_start;
        if (!forward && !backward && apart(box(a.controls), box(b.controls)))
            return true;
        if (forward != backward) {
            const Point &p = forward ? a.controls.back() : a.controls.front();
            if (cones_apart(rays(a.controls, p), rays(b.controls, p)) ||
                sides_apart(a.controls, !forward, b.controls, forward, p) ||
                (depth >= 2 && only_meet_at(a.controls, b.controls, p)))
                return true;
        }
        if (depth >= max_depth_)
            return false;
        const auto [a0, a1] = halve(a);
        const auto [b0, b1] = halve(b);
        for (const auto *x : {&a0, &a1})
            for (const auto *y : {&b0, &b1})
                if (!apart_pieces(*x, *y, forward, backward, depth + 1))
                    return false;
        return true;
    }
};

bool refine(const Segment &s, unsigned depth, unsigned max_depth, std::vector<Piece> &out) {
    if (monotone(s)) {
        out.push_back({s});
        return true;
    }
    if (depth >= max_depth)
        return false;
    const auto [l, r] = halve({s});
    return refine(l.controls, depth + 1, max_depth, out) && refine(r.controls, depth + 1, max_depth, out);
}

WindingMoments scaled(const WindingMoments &m, int k) {
    return {m.area * k, m.moment_x * k, m.moment_y * k, m.moment_xx * k, m.moment_xy * k, m.moment_yy * k};
}

void add(WindingMoments &a, const WindingMoments &b) {
    a.area += b.area;
    a.moment_x += b.moment_x;
    a.moment_y += b.moment_y;
    a.moment_xx += b.moment_xx;
    a.moment_xy += b.moment_xy;
    a.moment_yy += b.moment_yy;
}

} // namespace

FillMoments fill_moments(const Outline &outline, unsigned max_depth) {
    FillMoments result;
    std::vector<Outline> single;
    std::vector<WindingMoments> own;
    std::vector<int> orientation;
    try {
        for (const auto &c : outline.contours) {
            if (c.empty())
                continue;
            Outline o;
            o.units_per_em = outline.units_per_em;
            o.frame = outline.frame;
            o.contours = {c};
            own.push_back(winding_moments(o));
            single.push_back(std::move(o));
        }
    } catch (const std::invalid_argument &) {
        result.stop = FillStop::invalid_outline;
        return result;
    }

    // Refine every contour into injective pieces and prove the pieces meet
    // only at the joints between neighbours.
    std::vector<std::vector<Piece>> pieces(single.size());
    for (std::size_t c = 0; c < single.size(); ++c)
        for (const auto &s : single[c].contours[0])
            if (!refine(s, 0, max_depth, pieces[c])) {
                result.stop = FillStop::not_simple;
                return result;
            }
    const Separation separation(max_depth);
    for (std::size_t c = 0; c < pieces.size(); ++c) {
        const auto &p = pieces[c];
        const std::size_t n = p.size();
        for (std::size_t i = 0; i < n; ++i)
            for (std::size_t j = i + 1; j < n; ++j) {
                const bool forward = j == i + 1, backward = i == 0 && j == n - 1;
                if (!separation.apart_pieces(p[i], p[j], forward, backward, 0)) {
                    result.stop = FillStop::not_simple;
                    return result;
                }
            }
        for (std::size_t d = c + 1; d < pieces.size(); ++d)
            for (const auto &a : p)
                for (const auto &b : pieces[d])
                    if (!separation.apart_pieces(a, b, false, false, 0)) {
                        result.stop = FillStop::contours_meet;
                        return result;
                    }
    }

    // A simple closed contour has signed area +1 or -1 times its enclosed area.
    for (const auto &m : own)
        orientation.push_back(m.area > 0 ? 1 : -1);
    const std::size_t n = single.size();
    std::vector<std::vector<bool>> inside(n, std::vector<bool>(n, false));
    for (std::size_t c = 0; c < n; ++c)
        for (std::size_t d = 0; d < n; ++d) {
            if (c == d)
                continue;
            const auto w = winding_at(single[d], single[c].contours[0][0][0]);
            if (!w) {
                result.stop = FillStop::winding_undecided;
                return result;
            }
            inside[c][d] = *w != 0;
        }

    // The parent is the innermost container: the container with the most
    // containers of its own.
    result.parent.assign(n, -1);
    result.face_winding.assign(n, 0);
    std::vector<std::size_t> depth(n, 0);
    for (std::size_t c = 0; c < n; ++c)
        for (std::size_t d = 0; d < n; ++d)
            depth[c] += inside[c][d];
    for (std::size_t c = 0; c < n; ++c) {
        int w = orientation[c];
        for (std::size_t d = 0; d < n; ++d)
            if (inside[c][d]) {
                w += orientation[d];
                if (depth[d] + 1 == depth[c])
                    result.parent[c] = static_cast<int>(d);
            }
        result.face_winding[c] = w;
    }

    // The face of contour c is its disk minus the disks of its children.
    for (std::size_t c = 0; c < n; ++c) {
        if (result.face_winding[c] == 0)
            continue;
        add(result.moments, scaled(own[c], orientation[c]));
        for (std::size_t k = 0; k < n; ++k)
            if (result.parent[k] == static_cast<int>(c))
                add(result.moments, scaled(own[k], -orientation[k]));
    }
    return result;
}

} // namespace glyphometry
