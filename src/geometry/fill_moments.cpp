#include <glyphometry/glyph_math.hpp>
#include <glyphometry/measure.hpp>

#include "bezier_split.hpp"
#include "polynomial.hpp"
#include "segment_math.hpp"

#include <algorithm>
#include <stdexcept>

namespace glyphometry {

using namespace detail;

namespace {

// One piece of a contour. at_start and at_end mark the ends that are shared
// with the neighbouring pieces of the refined contour.
struct Piece {
    Segment controls;
    bool at_start = true, at_end = true;
    Box box = control_box(controls);
};

std::pair<Piece, Piece> halve(const Piece &p) {
    auto [left, right] = halves(p.controls);
    return {{std::move(left), p.at_start, false}, {std::move(right), false, p.at_end}};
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
        if (!is_zero(v))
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
    const auto f = from_bezier(c);
    if (is_zero(f))
        return false;
    const auto r = roots01(f, Rational(1, 2));
    const Rational end = apex_at_start ? 0 : 1;
    if (!r.enclosed.empty() || std::any_of(r.exact.begin(), r.exact.end(), [&](const Rational &t) { return t != end; }))
        return false;
    return evaluate(f, Rational(1, 2)) > 0;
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
        if (!forward && !backward && !boxes_meet(a.box, b.box))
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
        out.push_back({.controls = s});
        return true;
    }
    if (depth >= max_depth)
        return false;
    const auto [l, r] = halve({.controls = s});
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

Outline only_contour(const Outline &outline, const Contour &contour) {
    Outline out;
    out.units_per_em = outline.units_per_em;
    out.frame = outline.frame;
    out.contours = {contour};
    return out;
}

// Whether the contours are simple and apart from each other. Refines every
// contour into injective pieces and proves that the pieces meet only at the
// joints between neighbours.
FillStop find_contact(const std::vector<Outline> &contours, unsigned max_depth) {
    std::vector<std::vector<Piece>> pieces(contours.size());
    for (std::size_t c = 0; c < contours.size(); ++c)
        for (const auto &s : contours[c].contours[0])
            if (!refine(s, 0, max_depth, pieces[c]))
                return FillStop::not_simple;
    const Separation separation(max_depth);
    for (std::size_t c = 0; c < pieces.size(); ++c) {
        const auto &p = pieces[c];
        const std::size_t n = p.size();
        for (std::size_t i = 0; i < n; ++i)
            for (std::size_t j = i + 1; j < n; ++j) {
                const bool forward = j == i + 1, backward = i == 0 && j == n - 1;
                if (!separation.apart_pieces(p[i], p[j], forward, backward, 0))
                    return FillStop::not_simple;
            }
        for (std::size_t d = c + 1; d < pieces.size(); ++d)
            for (const auto &a : p)
                for (const auto &b : pieces[d])
                    if (!separation.apart_pieces(a, b, false, false, 0))
                        return FillStop::contours_meet;
    }
    return FillStop::complete;
}

// For each contour, the contours around it. No value when a winding number
// cannot be decided.
using Containers = std::vector<std::vector<std::size_t>>;
std::optional<Containers> find_containers(const std::vector<Outline> &contours) {
    Containers out(contours.size());
    for (std::size_t c = 0; c < contours.size(); ++c)
        for (std::size_t d = 0; d < contours.size(); ++d) {
            if (c == d)
                continue;
            const auto winding = winding_at(contours[d], contours[c].contours[0][0][0]);
            if (!winding)
                return std::nullopt;
            if (*winding != 0)
                out[c].push_back(d);
        }
    return out;
}

} // namespace

FillMoments fill_moments(const Outline &outline, unsigned max_depth) {
    FillMoments result;
    const auto stopped = [&](FillStop stop) {
        result.stop = stop;
        return result;
    };
    std::vector<Outline> contours;
    std::vector<WindingMoments> moments;
    try {
        for (const auto &c : outline.contours)
            if (!c.empty()) {
                contours.push_back(only_contour(outline, c));
                moments.push_back(winding_moments(contours.back()));
            }
    } catch (const std::invalid_argument &) {
        return stopped(FillStop::invalid_outline);
    }
    if (const auto contact = find_contact(contours, max_depth); contact != FillStop::complete)
        return stopped(contact);
    const auto containers = find_containers(contours);
    if (!containers)
        return stopped(FillStop::winding_undecided);

    // A simple closed contour has signed area +1 or -1 times its enclosed area.
    const std::size_t n = contours.size();
    std::vector<int> orientation;
    for (const auto &m : moments)
        orientation.push_back(m.area > 0 ? 1 : -1);
    result.parent.assign(n, -1);
    result.face_winding = orientation;
    for (std::size_t c = 0; c < n; ++c)
        for (const auto d : (*containers)[c]) {
            result.face_winding[c] += orientation[d];
            // The parent is the innermost container, the one that all the
            // other containers are around.
            if ((*containers)[d].size() + 1 == (*containers)[c].size())
                result.parent[c] = static_cast<int>(d);
        }

    // The face of a contour is its disk minus the disks of its children.
    for (std::size_t c = 0; c < n; ++c) {
        if (result.face_winding[c] != 0)
            add(result.moments, scaled(moments[c], orientation[c]));
        if (const int parent = result.parent[c]; parent >= 0 && result.face_winding[static_cast<std::size_t>(parent)] != 0)
            add(result.moments, scaled(moments[c], -orientation[c]));
    }
    return result;
}

} // namespace glyphometry
