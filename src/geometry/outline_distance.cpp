#include "horizontal_distance.hpp"
#include "bezier_split.hpp"
#include "polynomial.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace glyphometry {
namespace {

using boost::multiprecision::cpp_int;

void require_segment(const Segment &s) {
    if (s.size() < 2 || s.size() > 4)
        throw std::invalid_argument("Expected a line, quadratic or cubic segment");
}

std::pair<std::size_t, std::size_t> validate_inputs(const Outline &a, const Outline &b,
                                                    const Rational &tolerance,
                                                    const char *tol_message) {
    if (tolerance <= 0)
        throw std::invalid_argument(tol_message);
    std::size_t count_a = 0, count_b = 0;
    for (const auto &c : a.contours)
        for (const auto &s : c) {
            require_segment(s);
            ++count_a;
        }
    for (const auto &c : b.contours)
        for (const auto &s : c) {
            require_segment(s);
            ++count_b;
        }
    return {count_a, count_b};
}

Point minus(const Point &a, const Point &b) { return {a.x - b.x, a.y - b.y}; }
Rational cross(const Point &a, const Point &b) { return a.x * b.y - a.y * b.x; }
Rational dot(const Point &a, const Point &b) { return a.x * b.x + a.y * b.y; }
Rational norm2(const Point &a) { return dot(a, a); }
Rational abs_rat(const Rational &v) { return v < 0 ? -v : v; }

// Outward rational enclosure [lo, hi] of sqrt(v) for v >= 0.
std::pair<Rational, Rational> sqrt_bounds(const Rational &v, const Rational &tolerance) {
    if (v == 0)
        return {0, 0};
    unsigned bits = 64;
    const cpp_int tol_num = numerator(tolerance);
    const cpp_int four_den = 4 * denominator(tolerance);
    if (four_den > tol_num) {
        const cpp_int ratio = (four_den + tol_num - 1) / tol_num;
        const unsigned need = static_cast<unsigned>(boost::multiprecision::msb(ratio)) + 1;
        if (need > bits)
            bits = need;
    }
    while ((cpp_int(1) << bits) * tol_num < four_den)
        ++bits;
    const cpp_int p = numerator(v), q = denominator(v);
    const cpp_int scale = cpp_int(1) << bits;
    const cpp_int prod = p * q * scale * scale;
    const cpp_int s = boost::multiprecision::sqrt(prod);
    const Rational lo(s, q * scale);
    if (s * s == prod)
        return {lo, lo};
    return {lo, Rational(s + 1, q * scale)};
}

struct Box {
    Rational xmin{}, ymin{}, xmax{}, ymax{};
};

Box control_box(const Segment &s) {
    Box b{s[0].x, s[0].y, s[0].x, s[0].y};
    for (std::size_t i = 1; i < s.size(); ++i) {
        b.xmin = std::min(b.xmin, s[i].x);
        b.ymin = std::min(b.ymin, s[i].y);
        b.xmax = std::max(b.xmax, s[i].x);
        b.ymax = std::max(b.ymax, s[i].y);
    }
    return b;
}

bool boxes_overlap(const Box &a, const Box &b) {
    return a.xmin <= b.xmax && b.xmin <= a.xmax && a.ymin <= b.ymax && b.ymin <= a.ymax;
}

Rational box_dist2(const Box &a, const Box &b) {
    Rational dx = 0;
    if (a.xmax < b.xmin)
        dx = b.xmin - a.xmax;
    else if (b.xmax < a.xmin)
        dx = a.xmin - b.xmax;
    Rational dy = 0;
    if (a.ymax < b.ymin)
        dy = b.ymin - a.ymax;
    else if (b.ymax < a.ymin)
        dy = a.ymin - b.ymax;
    return dx * dx + dy * dy;
}

bool on_box(const Point &p, const Point &q, const Point &r) {
    return std::min(p.x, q.x) <= r.x && r.x <= std::max(p.x, q.x) &&
           std::min(p.y, q.y) <= r.y && r.y <= std::max(p.y, q.y);
}

bool chords_intersect(const Point &a, const Point &b, const Point &c, const Point &d) {
    if (std::max(a.x, b.x) < std::min(c.x, d.x) || std::max(c.x, d.x) < std::min(a.x, b.x) ||
        std::max(a.y, b.y) < std::min(c.y, d.y) || std::max(c.y, d.y) < std::min(a.y, b.y))
        return false;
    const Point ab = minus(b, a), cd = minus(d, c);
    const Rational d1 = cross(ab, minus(c, a));
    const Rational d2 = cross(ab, minus(d, a));
    const Rational d3 = cross(cd, minus(a, c));
    const Rational d4 = cross(cd, minus(b, c));
    if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) &&
        ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0)))
        return true;
    return (d1 == 0 && on_box(a, b, c)) || (d2 == 0 && on_box(a, b, d)) ||
           (d3 == 0 && on_box(c, d, a)) || (d4 == 0 && on_box(c, d, b));
}

bool point_in_noncollinear_triangle(const Point &p, const Point &a, const Point &b, const Point &c) {
    if (cross(minus(b, a), minus(c, a)) == 0)
        return false;
    const Rational c1 = cross(minus(b, a), minus(p, a));
    const Rational c2 = cross(minus(c, b), minus(p, b));
    const Rational c3 = cross(minus(a, c), minus(p, c));
    return (c1 >= 0 && c2 >= 0 && c3 >= 0) || (c1 <= 0 && c2 <= 0 && c3 <= 0);
}

bool point_in_any_triangle(const Point &p, const Segment &s) {
    for (std::size_t i = 0; i < s.size(); ++i)
        for (std::size_t j = i + 1; j < s.size(); ++j)
            for (std::size_t k = j + 1; k < s.size(); ++k)
                if (point_in_noncollinear_triangle(p, s[i], s[j], s[k]))
                    return true;
    return false;
}

std::pair<Rational, Rational> project_to_chord(const Point &q, const Point &a, const Point &b) {
    const Point d = minus(b, a);
    const Rational len2 = norm2(d);
    Rational t = len2 == 0 ? Rational(0) : dot(minus(q, a), d) / len2;
    t = std::clamp(t, Rational(0), Rational(1));
    const Point p{a.x + d.x * t, a.y + d.y * t};
    return {norm2(minus(q, p)), t};
}

// Exact squared Euclidean distance between convex hulls of sa and sb.
Rational hull_pair_distance2(const Segment &sa, const Segment &sb) {
    for (std::size_t i = 0; i < sa.size(); ++i)
        for (std::size_t j = i + 1; j < sa.size(); ++j)
            for (std::size_t k = 0; k < sb.size(); ++k)
                for (std::size_t l = k + 1; l < sb.size(); ++l)
                    if (chords_intersect(sa[i], sa[j], sb[k], sb[l]))
                        return 0;
    for (const auto &p : sa)
        if (point_in_any_triangle(p, sb))
            return 0;
    for (const auto &p : sb)
        if (point_in_any_triangle(p, sa))
            return 0;

    Rational best = norm2(minus(sa[0], sb[0]));
    for (const auto &p : sa)
        for (std::size_t k = 0; k < sb.size(); ++k)
            for (std::size_t l = k + 1; l < sb.size(); ++l)
                best = std::min(best, project_to_chord(p, sb[k], sb[l]).first);
    for (const auto &q : sb)
        for (std::size_t i = 0; i < sa.size(); ++i)
            for (std::size_t j = i + 1; j < sa.size(); ++j)
                best = std::min(best, project_to_chord(q, sa[i], sa[j]).first);
    return best;
}

Rational control_diameter2(const Segment &s) {
    Rational d = 0;
    for (std::size_t i = 0; i < s.size(); ++i)
        for (std::size_t j = i + 1; j < s.size(); ++j)
            d = std::max(d, norm2(minus(s[i], s[j])));
    return d;
}

// Closed-form exact intersection for two line segments; returns parameters (ta, tb) if they meet.
std::optional<std::pair<Rational, Rational>> line_line_intersection(const Segment &sa, const Segment &sb) {
    const Point &a0 = sa[0], &a1 = sa[1], &b0 = sb[0], &b1 = sb[1];
    const Point da = minus(a1, a0), db = minus(b1, b0);
    const Rational denom = cross(da, db);
    if (denom != 0) {
        const Point r = minus(b0, a0);
        const Rational ta = cross(r, db) / denom;
        const Rational tb = cross(r, da) / denom;
        if (ta >= 0 && ta <= 1 && tb >= 0 && tb <= 1)
            return std::pair{ta, tb};
        return std::nullopt;
    }
    const Rational len_a2 = norm2(da), len_b2 = norm2(db);
    if (len_a2 == 0 && len_b2 == 0) {
        if (a0 == b0)
            return std::pair{Rational(0), Rational(0)};
        return std::nullopt;
    }
    if (len_a2 == 0) {
        const auto [d2, tb] = project_to_chord(a0, b0, b1);
        if (d2 == 0)
            return std::pair{Rational(0), tb};
        return std::nullopt;
    }
    if (len_b2 == 0) {
        const auto [d2, ta] = project_to_chord(b0, a0, a1);
        if (d2 == 0)
            return std::pair{ta, Rational(0)};
        return std::nullopt;
    }
    if (cross(minus(b0, a0), da) != 0)
        return std::nullopt;
    const Rational t0 = dot(minus(b0, a0), da) / len_a2;
    const Rational t1 = dot(minus(b1, a0), da) / len_a2;
    const Rational lo = std::max(Rational(0), std::min(t0, t1));
    const Rational hi = std::min(Rational(1), std::max(t0, t1));
    if (lo <= hi) {
        const Point p{a0.x + da.x * lo, a0.y + da.y * lo};
        const Rational tb = std::clamp(dot(minus(p, b0), db) / len_b2, Rational(0), Rational(1));
        return std::pair{lo, tb};
    }
    return std::nullopt;
}

bool is_constant_segment(const Segment &s) {
    return std::all_of(s.begin() + 1, s.end(), [&](const Point &p) { return p == s.front(); });
}

std::vector<Rational> segment_coords(const Segment &s, Rational Point::*axis) {
    std::vector<Rational> c;
    c.reserve(s.size());
    for (const auto &p : s)
        c.push_back(p.*axis);
    return c;
}

// Checks whether a non-constant segment passes through point p; returns parameter if found.
std::optional<Rational> parameter_at_point(const Segment &s, const Point &p, const Rational &tolerance) {
    const auto fx = detail::subtract(detail::from_bezier(segment_coords(s, &Point::x)), {p.x});
    const auto fy = detail::subtract(detail::from_bezier(segment_coords(s, &Point::y)), {p.y});
    const auto g = detail::gcd(fx, fy);
    if (g.size() <= 1)
        return std::nullopt;
    const auto roots = detail::roots01(g, tolerance);
    if (!roots.exact.empty())
        return roots.exact.front();
    if (!roots.enclosed.empty())
        return (roots.enclosed.front()[0] + roots.enclosed.front()[1]) / 2;
    return std::nullopt;
}

std::optional<std::tuple<Rational, Rational, Point, Point>>
segments_meet(const Segment &sa, const Segment &sb, const Rational &tolerance) {
    const bool const_a = is_constant_segment(sa);
    const bool const_b = is_constant_segment(sb);
    if (const_a && const_b) {
        if (sa.front() == sb.front())
            return std::tuple{Rational(0), Rational(0), sa.front(), sb.front()};
        return std::nullopt;
    }
    if (const_a) {
        if (const auto tb = parameter_at_point(sb, sa.front(), tolerance))
            return std::tuple{Rational(0), *tb, sa.front(), evaluate(sb, *tb)};
        return std::nullopt;
    }
    if (const_b) {
        if (const auto ta = parameter_at_point(sa, sb.front(), tolerance))
            return std::tuple{*ta, Rational(0), evaluate(sa, *ta), sb.front()};
        return std::nullopt;
    }
    const auto iset = intersections(sa, sb, tolerance);
    if (iset.points.empty() && !iset.coincident)
        return std::nullopt;
    if (!iset.points.empty()) {
        const auto &ix = iset.points.front();
        if (ix.exact)
            return std::tuple{ix.ta_lower, ix.tb_lower, ix.lower, ix.lower};
        const Rational ta = (ix.ta_lower + ix.ta_upper) / 2;
        const Rational tb = (ix.tb_lower + ix.tb_upper) / 2;
        return std::tuple{ta, tb, evaluate(sa, ta), evaluate(sb, tb)};
    }
    return std::tuple{Rational(0), Rational(0), sa.front(), evaluate(sb, 0)};
}

// Minimum x of conv(s) \cap {y = y0}, and maximum x of conv(s) \cap {y = y0}.
std::pair<Rational, Rational> conv_x_bounds_at_y(const Segment &s, const Rational &y0) {
    bool has = false;
    Rational lo{}, hi{};
    const auto include = [&](const Rational &x) {
        if (!has) {
            lo = hi = x;
            has = true;
        } else {
            lo = std::min(lo, x);
            hi = std::max(hi, x);
        }
    };
    for (const auto &p : s) {
        if (p.y == y0)
            include(p.x);
    }
    for (std::size_t i = 0; i < s.size(); ++i) {
        for (std::size_t j = i + 1; j < s.size(); ++j) {
            if ((s[i].y < y0 && s[j].y > y0) || (s[j].y < y0 && s[i].y > y0)) {
                const Rational dy = s[j].y - s[i].y;
                include(s[i].x + (s[j].x - s[i].x) * (y0 - s[i].y) / dy);
            }
        }
    }
    return {lo, hi};
}

// Midpoint bisection alone never reaches a non-dyadic isolated tangency.
// Split at rational interior extrema of the height, or of x for a flat
// segment. Irrational roots stay inside the ordinary hull search.
std::vector<Rational> rational_turns(const Segment &s, Rational Point::*axis) {
    if (s.size() == 2)
        return {};
    const auto [lo, hi] = std::minmax(s.front().*axis, s.back().*axis);
    if (std::all_of(s.begin() + 1, s.end() - 1,
                    [&](const Point &p) { return lo <= p.*axis && p.*axis <= hi; }))
        return {};

    // Bernstein derivative divided by the degree, in the power basis.
    const Rational c = s[1].*axis - s[0].*axis;
    const Rational d = s[2].*axis - s[1].*axis;
    const Rational b = (s.size() - 2) * (d - c);
    const Rational a = s.size() == 4 ? Rational(c - 2 * d + s[3].*axis - s[2].*axis) : Rational(0);
    std::vector<Rational> cuts;
    const auto add = [&](const Rational &t) {
        if (t > 0 && t < 1)
            cuts.push_back(t);
    };
    if (a == 0) {
        if (b != 0)
            add(-c / b);
    } else {
        const Rational disc = b * b - 4 * a * c;
        if (disc > 0) {
            const cpp_int n = numerator(disc), m = denominator(disc);
            const cpp_int product = n * m;
            const cpp_int root = boost::multiprecision::sqrt(product);
            if (root * root == product) {
                const Rational delta(root, m);
                add((-b - delta) / (2 * a));
                add((-b + delta) / (2 * a));
                std::sort(cuts.begin(), cuts.end());
            }
        }
    }
    return cuts;
}

struct HorizontalArc {
    Segment segment;
    Box box;
};

std::vector<HorizontalArc> horizontal_arcs(const Outline &outline, std::size_t count) {
    std::vector<HorizontalArc> arcs;
    arcs.reserve(count);
    for (const auto &contour : outline.contours) {
        for (const auto &s : contour) {
            const auto box = control_box(s);
            const auto cuts = rational_turns(s, box.ymin == box.ymax ? &Point::x : &Point::y);
            if (cuts.empty()) {
                arcs.push_back({s, box});
                continue;
            }
            Rational previous = 0;
            Segment tail = s;
            for (const auto &t : cuts) {
                auto [left, right] = split(tail, (t - previous) / (1 - previous));
                const auto bounds = control_box(left);
                arcs.push_back({std::move(left), bounds});
                tail = std::move(right);
                previous = t;
            }
            const auto bounds = control_box(tail);
            arcs.push_back({std::move(tail), bounds});
        }
    }
    return arcs;
}

// At a hull extremum a non-flat curve can only attain the height at
// an endpoint: every Bernstein weight is positive in the open interval.
std::optional<Rational> boundary_x(const Segment &s, const Box &box, const Rational &y, bool maximum) {
    if (box.ymin == box.ymax)
        return maximum ? box.xmax : box.xmin;
    const auto &a = s.front(), &b = s.back();
    if (a.y == y && b.y == y)
        return maximum ? std::max(a.x, b.x) : std::min(a.x, b.x);
    if (a.y == y)
        return a.x;
    if (b.y == y)
        return b.x;
    return std::nullopt;
}

// Minimum horizontal gap on the y = 0 slice of the hull difference.
std::optional<Rational> minkowski_horizontal_lower(const Segment &sa, const Box &a, const Segment &sb, const Box &b) {
    if (a.ymax < b.ymin || b.ymax < a.ymin)
        return std::nullopt;
    if (a.ymax == b.ymin || b.ymax == a.ymin) {
        const auto &y = std::max(a.ymin, b.ymin);
        const auto left = boundary_x(sa, a, y, true);
        const auto right = boundary_x(sb, b, y, false);
        if (!left || !right)
            return std::nullopt;
        return *right - *left;
    }
    std::vector<Point> diff;
    diff.reserve(sa.size() * sb.size());
    for (const auto &pa : sa)
        for (const auto &pb : sb)
            diff.push_back(minus(pb, pa));

    bool has_lower = false;
    Rational lower{};
    const auto include = [&](const Rational &x) {
        lower = has_lower ? std::min(lower, x) : x;
        has_lower = true;
    };
    for (const auto &u : diff) {
        if (u.y == 0)
            include(u.x);
    }
    for (const auto &u : diff) {
        if (u.y >= 0)
            continue;
        for (const auto &v : diff) {
            if (v.y <= 0)
                continue;
            include((v.y * u.x - u.y * v.x) / (v.y - u.y));
        }
    }
    return lower;
}

Rational segment_y_x_score(const Segment &s) {
    Rational ymin = s[0].y, ymax = s[0].y;
    for (std::size_t i = 1; i < s.size(); ++i) {
        ymin = std::min(ymin, s[i].y);
        ymax = std::max(ymax, s[i].y);
    }
    Rational x_dev = 0;
    const std::size_t n = s.size() - 1;
    for (std::size_t k = 1; k < n; ++k) {
        const Rational w(k, n);
        const Rational chord_x = s.front().x + (s.back().x - s.front().x) * w;
        x_dev = std::max(x_dev, abs_rat(s[k].x - chord_x));
    }
    return (ymax - ymin) + x_dev;
}

} // namespace

std::optional<OutlineDistance> curve_distance(const Outline &a, const Outline &b,
                                              const Rational &tolerance) {
    const auto [count_a, count_b] =
        validate_inputs(a, b, tolerance, "Curve distance tolerance must be positive");
    if (count_a == 0 || count_b == 0)
        return std::nullopt;

    struct SegInfo {
        std::size_t contour, segment;
        Box box;
        const Segment *ptr;
    };
    std::vector<SegInfo> segs_a, segs_b;
    segs_a.reserve(count_a);
    segs_b.reserve(count_b);
    for (std::size_t ci = 0; ci < a.contours.size(); ++ci)
        for (std::size_t si = 0; si < a.contours[ci].size(); ++si)
            segs_a.push_back({ci, si, control_box(a.contours[ci][si]), &a.contours[ci][si]});
    for (std::size_t ci = 0; ci < b.contours.size(); ++ci)
        for (std::size_t si = 0; si < b.contours[ci].size(); ++si)
            segs_b.push_back({ci, si, control_box(b.contours[ci][si]), &b.contours[ci][si]});

    std::optional<OutlineDistance> best;
    const auto offer = [&](std::size_t ci_a, std::size_t si_a, const Rational &ta, const Point &pa,
                           std::size_t ci_b, std::size_t si_b, const Rational &tb, const Point &pb) {
        const Rational d2 = norm2(minus(pa, pb));
        if (!best || d2 < best->distance2_upper)
            best = OutlineDistance{ci_a, si_a, ta, pa, ci_b, si_b, tb, pb, 0, d2, 0, 0, false};
    };

    const auto offer_projection_to_line = [&](std::size_t ci_a, std::size_t si_a, const Segment &line_a,
                                              const Rational &lo_a, const Rational &hi_a,
                                              std::size_t ci_b, std::size_t si_b, const Rational &tb,
                                              const Point &pb, bool flip) {
        const auto [d2, t_local] = project_to_chord(pb, line_a[0], line_a[1]);
        const Rational ta = lo_a + (hi_a - lo_a) * t_local;
        const Point pa{line_a[0].x + (line_a[1].x - line_a[0].x) * t_local,
                       line_a[0].y + (line_a[1].y - line_a[0].y) * t_local};
        if (!flip) {
            if (!best || d2 < best->distance2_upper)
                best = OutlineDistance{ci_a, si_a, ta, pa, ci_b, si_b, tb, pb, 0, d2, 0, 0, false};
        } else {
            if (!best || d2 < best->distance2_upper)
                best = OutlineDistance{ci_b, si_b, tb, pb, ci_a, si_a, ta, pa, 0, d2, 0, 0, false};
        }
    };

    // Pass 1: initialize upper bound from endpoints and exact line projections/intersections.
    for (const auto &sa_info : segs_a) {
        const Segment &sa = *sa_info.ptr;
        for (const auto &sb_info : segs_b) {
            if (best && box_dist2(sa_info.box, sb_info.box) >= best->distance2_upper)
                continue;
            const Segment &sb = *sb_info.ptr;
            offer(sa_info.contour, sa_info.segment, 0, sa.front(), sb_info.contour, sb_info.segment, 0, sb.front());
            offer(sa_info.contour, sa_info.segment, 0, sa.front(), sb_info.contour, sb_info.segment, 1, sb.back());
            offer(sa_info.contour, sa_info.segment, 1, sa.back(), sb_info.contour, sb_info.segment, 0, sb.front());
            offer(sa_info.contour, sa_info.segment, 1, sa.back(), sb_info.contour, sb_info.segment, 1, sb.back());
            if (sa.size() == 2 && sb.size() == 2) {
                if (const auto hit = line_line_intersection(sa, sb)) {
                    const auto [ta, tb] = *hit;
                    const Point p = evaluate(sa, ta);
                    return OutlineDistance{sa_info.contour, sa_info.segment, ta, p,
                                           sb_info.contour, sb_info.segment, tb, p,
                                           0, 0, 0, 0, false};
                }
                offer_projection_to_line(sa_info.contour, sa_info.segment, sa, 0, 1,
                                         sb_info.contour, sb_info.segment, 0, sb.front(), false);
                offer_projection_to_line(sa_info.contour, sa_info.segment, sa, 0, 1,
                                         sb_info.contour, sb_info.segment, 1, sb.back(), false);
                offer_projection_to_line(sb_info.contour, sb_info.segment, sb, 0, 1,
                                         sa_info.contour, sa_info.segment, 0, sa.front(), true);
                offer_projection_to_line(sb_info.contour, sb_info.segment, sb, 0, 1,
                                         sa_info.contour, sa_info.segment, 1, sa.back(), true);
            } else if (sa.size() == 2) {
                offer_projection_to_line(sa_info.contour, sa_info.segment, sa, 0, 1,
                                         sb_info.contour, sb_info.segment, 0, sb.front(), false);
                offer_projection_to_line(sa_info.contour, sa_info.segment, sa, 0, 1,
                                         sb_info.contour, sb_info.segment, 1, sb.back(), false);
            } else if (sb.size() == 2) {
                offer_projection_to_line(sb_info.contour, sb_info.segment, sb, 0, 1,
                                         sa_info.contour, sa_info.segment, 0, sa.front(), true);
                offer_projection_to_line(sb_info.contour, sb_info.segment, sb, 0, 1,
                                         sa_info.contour, sa_info.segment, 1, sa.back(), true);
            }
            if (best->distance2_upper == 0)
                return best;
        }
    }

    struct PiecePair {
        Rational lower;
        std::size_t ci_a, si_a;
        Rational lo_a, hi_a;
        Segment sa;
        std::size_t ci_b, si_b;
        Rational lo_b, hi_b;
        Segment sb;
    };
    const auto later = [](const PiecePair &x, const PiecePair &y) { return x.lower > y.lower; };
    std::vector<PiecePair> heap;

    const Rational half_tol = tolerance / 2;
    const Rational half_tol2 = half_tol * half_tol;
    const Rational meet_tol = std::min<Rational>(Rational(1, 1 << 20), half_tol / 64);

    // Pass 2: populate heap with unresolved segment pairs whose hull bound beats best.
    for (const auto &sa_info : segs_a) {
        const Segment &sa = *sa_info.ptr;
        for (const auto &sb_info : segs_b) {
            const Segment &sb = *sb_info.ptr;
            if (sa.size() == 2 && sb.size() == 2)
                continue;
            if (box_dist2(sa_info.box, sb_info.box) >= best->distance2_upper)
                continue;
            const Rational lower = hull_pair_distance2(sa, sb);
            if (lower == 0) {
                if (const auto hit = segments_meet(sa, sb, meet_tol)) {
                    const auto &[ta, tb, pa, pb] = *hit;
                    offer(sa_info.contour, sa_info.segment, ta, pa, sb_info.contour, sb_info.segment, tb, pb);
                    if (best->distance2_upper == 0)
                        return best;
                }
            }
            if (lower < best->distance2_upper) {
                heap.push_back({lower, sa_info.contour, sa_info.segment, 0, 1, sa,
                                sb_info.contour, sb_info.segment, 0, 1, sb});
            }
            if (best->distance2_upper <= half_tol2)
                break;
        }
        if (best->distance2_upper <= half_tol2)
            break;
    }
    std::make_heap(heap.begin(), heap.end(), later);

    const auto push_child = [&](std::size_t ci_a, std::size_t si_a, const Rational &lo_a,
                                const Rational &hi_a, Segment sa,
                                std::size_t ci_b, std::size_t si_b, const Rational &lo_b,
                                const Rational &hi_b, Segment sb) {
        if (box_dist2(control_box(sa), control_box(sb)) >= best->distance2_upper)
            return;
        const Rational lower = hull_pair_distance2(sa, sb);
        if (lower < best->distance2_upper) {
            heap.push_back({lower, ci_a, si_a, lo_a, hi_a, std::move(sa),
                            ci_b, si_b, lo_b, hi_b, std::move(sb)});
            std::push_heap(heap.begin(), heap.end(), later);
        }
    };

    for (std::size_t steps = 0; !heap.empty() && steps < 100000 && heap.size() < 60000; ++steps) {
        const Rational U = best->distance2_upper;
        const Rational L = std::min(U, heap.front().lower);
        if (U - L <= half_tol2 || (L > 0 && (U - L) * (U - L) <= 4 * L * half_tol2))
            break;

        std::pop_heap(heap.begin(), heap.end(), later);
        PiecePair p = std::move(heap.back());
        heap.pop_back();

        const Rational diam_a = control_diameter2(p.sa);
        const Rational diam_b = control_diameter2(p.sb);
        const bool split_a = !(diam_b > 4 * diam_a);
        const bool split_b = !(diam_a > 4 * diam_b);

        if (split_a && split_b) {
            const Rational mid_a = (p.lo_a + p.hi_a) / 2;
            const Rational mid_b = (p.lo_b + p.hi_b) / 2;
            auto [la, ra] = detail::halves(std::move(p.sa));
            auto [lb, rb] = detail::halves(std::move(p.sb));
            const Point &ma = la.back(), &mb = lb.back();
            offer(p.ci_a, p.si_a, mid_a, ma, p.ci_b, p.si_b, mid_b, mb);
            offer(p.ci_a, p.si_a, mid_a, ma, p.ci_b, p.si_b, p.lo_b, lb.front());
            offer(p.ci_a, p.si_a, mid_a, ma, p.ci_b, p.si_b, p.hi_b, rb.back());
            offer(p.ci_a, p.si_a, p.lo_a, la.front(), p.ci_b, p.si_b, mid_b, mb);
            offer(p.ci_a, p.si_a, p.hi_a, ra.back(), p.ci_b, p.si_b, mid_b, mb);
            if (best->distance2_upper == 0)
                return best;
            push_child(p.ci_a, p.si_a, p.lo_a, mid_a, la, p.ci_b, p.si_b, p.lo_b, mid_b, lb);
            push_child(p.ci_a, p.si_a, p.lo_a, mid_a, std::move(la), p.ci_b, p.si_b, mid_b, p.hi_b, rb);
            push_child(p.ci_a, p.si_a, mid_a, p.hi_a, ra, p.ci_b, p.si_b, p.lo_b, mid_b, std::move(lb));
            push_child(p.ci_a, p.si_a, mid_a, p.hi_a, std::move(ra), p.ci_b, p.si_b, mid_b, p.hi_b, std::move(rb));
        } else if (split_a) {
            const Rational mid_a = (p.lo_a + p.hi_a) / 2;
            auto [la, ra] = detail::halves(std::move(p.sa));
            const Point &ma = la.back();
            offer(p.ci_a, p.si_a, mid_a, ma, p.ci_b, p.si_b, p.lo_b, p.sb.front());
            offer(p.ci_a, p.si_a, mid_a, ma, p.ci_b, p.si_b, p.hi_b, p.sb.back());
            if (p.sb.size() == 2)
                offer_projection_to_line(p.ci_b, p.si_b, p.sb, p.lo_b, p.hi_b,
                                         p.ci_a, p.si_a, mid_a, ma, true);
            if (best->distance2_upper == 0)
                return best;
            push_child(p.ci_a, p.si_a, p.lo_a, mid_a, std::move(la), p.ci_b, p.si_b, p.lo_b, p.hi_b, p.sb);
            push_child(p.ci_a, p.si_a, mid_a, p.hi_a, std::move(ra), p.ci_b, p.si_b, p.lo_b, p.hi_b, std::move(p.sb));
        } else {
            const Rational mid_b = (p.lo_b + p.hi_b) / 2;
            auto [lb, rb] = detail::halves(std::move(p.sb));
            const Point &mb = lb.back();
            offer(p.ci_a, p.si_a, p.lo_a, p.sa.front(), p.ci_b, p.si_b, mid_b, mb);
            offer(p.ci_a, p.si_a, p.hi_a, p.sa.back(), p.ci_b, p.si_b, mid_b, mb);
            if (p.sa.size() == 2)
                offer_projection_to_line(p.ci_a, p.si_a, p.sa, p.lo_a, p.hi_a,
                                         p.ci_b, p.si_b, mid_b, mb, false);
            if (best->distance2_upper == 0)
                return best;
            push_child(p.ci_a, p.si_a, p.lo_a, p.hi_a, p.sa, p.ci_b, p.si_b, p.lo_b, mid_b, std::move(lb));
            push_child(p.ci_a, p.si_a, p.lo_a, p.hi_a, std::move(p.sa), p.ci_b, p.si_b, mid_b, p.hi_b, std::move(rb));
        }
    }

    const Rational d2_lo = heap.empty() ? best->distance2_upper
                                        : std::min(best->distance2_upper, heap.front().lower);
    const Rational d2_hi = best->distance2_upper;
    best->distance2_lower = d2_lo;
    best->lower = sqrt_bounds(d2_lo, tolerance).first;
    best->upper = sqrt_bounds(d2_hi, tolerance).second;
    best->overlapping = false;
    return best;
}

std::optional<OutlineDistance> fill_distance(const Outline &a, const Outline &b,
                                             const Rational &tolerance) {
    auto d = curve_distance(a, b, tolerance);
    if (!d)
        return std::nullopt;

    const auto make_overlapping = [&](OutlineDistance res) {
        res.distance2_lower = 0;
        res.distance2_upper = 0;
        res.lower = 0;
        res.upper = 0;
        res.overlapping = true;
        return res;
    };

    if (d->distance2_lower == 0) {
        if (d->distance2_upper == 0)
            return make_overlapping(*d);
        std::vector<std::tuple<std::size_t, std::size_t, Box>> boxes_b;
        for (std::size_t ci_b = 0; ci_b < b.contours.size(); ++ci_b)
            for (std::size_t si_b = 0; si_b < b.contours[ci_b].size(); ++si_b)
                boxes_b.emplace_back(ci_b, si_b, control_box(b.contours[ci_b][si_b]));

        for (std::size_t ci_a = 0; ci_a < a.contours.size(); ++ci_a) {
            for (std::size_t si_a = 0; si_a < a.contours[ci_a].size(); ++si_a) {
                const Segment &sa = a.contours[ci_a][si_a];
                const Box box_a = control_box(sa);
                for (const auto &[ci_b, si_b, box_b] : boxes_b) {
                    if (!boxes_overlap(box_a, box_b))
                        continue;
                    if (const auto hit = segments_meet(sa, b.contours[ci_b][si_b], tolerance)) {
                        const auto &[ta, tb, pa, pb] = *hit;
                        return make_overlapping(OutlineDistance{ci_a, si_a, ta, pa, ci_b, si_b, tb, pb});
                    }
                }
            }
        }
    }

    for (const auto &ca : a.contours) {
        if (ca.empty())
            continue;
        const auto in_b = contains(b, ca[0].front());
        if (!in_b || *in_b)
            return make_overlapping(*d);
    }
    for (const auto &cb : b.contours) {
        if (cb.empty())
            continue;
        const auto in_a = contains(a, cb[0].front());
        if (!in_a || *in_a)
            return make_overlapping(*d);
    }

    d->overlapping = false;
    return d;
}

std::optional<HorizontalDistance> horizontal_distance(const Outline &left, const Outline &right,
                                                      const Rational &tolerance) {
    return detail::horizontal_distance(left, right, tolerance, {});
}

std::optional<HorizontalDistance> detail::horizontal_distance(const Outline &left, const Outline &right,
                                                              const Rational &tolerance, std::stop_token stop) {
    const auto checkpoint = [&] {
        if (stop.stop_requested())
            throw std::runtime_error("Horizontal distance cancelled");
    };
    checkpoint();
    const auto [count_l, count_r] =
        validate_inputs(left, right, tolerance, "Horizontal distance tolerance must be positive");
    if (count_l == 0 || count_r == 0)
        return std::nullopt;

    std::optional<HorizontalDistance> best;
    const auto offer_y = [&](const Segment &sa, const Segment &sb, const Rational &y0) {
        Rational x_left = conv_x_bounds_at_y(sa, y0).first;
        if (sa.front().y == y0)
            x_left = std::max(x_left, sa.front().x);
        if (sa.back().y == y0)
            x_left = std::max(x_left, sa.back().x);

        Rational x_right = conv_x_bounds_at_y(sb, y0).second;
        if (sb.front().y == y0)
            x_right = std::min(x_right, sb.front().x);
        if (sb.back().y == y0)
            x_right = std::min(x_right, sb.back().x);

        const Rational sep = x_right - x_left;
        if (!best || sep < best->upper)
            best = HorizontalDistance{0, sep, y0};
    };

    const auto offer_overlap = [&](const Segment &sa, const Segment &sb) {
        const auto [ya0, ya1] = std::minmax(sa.front().y, sa.back().y);
        const auto [yb0, yb1] = std::minmax(sb.front().y, sb.back().y);
        const Rational ov_lo = std::max(ya0, yb0);
        const Rational ov_hi = std::min(ya1, yb1);
        if (ov_lo > ov_hi)
            return;
        offer_y(sa, sb, ov_lo);
        if (ov_hi > ov_lo) {
            offer_y(sa, sb, ov_hi);
            offer_y(sa, sb, (ov_lo + ov_hi) / 2);
        }
    };

    struct PiecePair {
        Rational lower;
        Segment sa, sb;
        unsigned depth{};
    };
    const auto later = [](const PiecePair &x, const PiecePair &y) { return x.lower > y.lower; };
    std::vector<PiecePair> heap;
    constexpr std::size_t max_active = 60'000, max_steps = 100'000, max_pairs = 2'000'000;
    constexpr unsigned max_depth = 192;
    std::optional<Rational> deferred;
    const auto retain_lower = [&](const Rational &bound) {
        if (!deferred || bound < *deferred)
            deferred = bound;
    };

    auto lhs = horizontal_arcs(left, count_l);
    auto rhs = horizontal_arcs(right, count_r);
    // The box gap bounds all remaining pairs in each row. The first
    // column gives the corresponding bound over all remaining rows.
    std::sort(lhs.begin(), lhs.end(), [](const auto &a, const auto &b) { return a.box.xmax > b.box.xmax; });
    std::sort(rhs.begin(), rhs.end(), [](const auto &a, const auto &b) { return a.box.xmin < b.box.xmin; });
    std::size_t visited = 0;
    for (const auto &a : lhs) {
        const Rational row_bound = rhs.front().box.xmin - a.box.xmax;
        if (best && row_bound >= best->upper)
            break;
        for (const auto &b : rhs) {
            if ((visited & 63u) == 0)
                checkpoint();
            if (visited == max_pairs)
                break;
            ++visited;
            if (best && b.box.xmin - a.box.xmax >= best->upper)
                break;
            const auto lower = minkowski_horizontal_lower(a.segment, a.box, b.segment, b.box);
            if (!lower || (best && *lower >= best->upper))
                continue;
            offer_overlap(a.segment, b.segment);
            if (best && *lower >= best->upper)
                continue;
            if (heap.size() < max_active)
                heap.push_back({*lower, a.segment, b.segment, 0});
            else
                retain_lower(*lower);
        }
        if (visited == max_pairs) {
            retain_lower(row_bound);
            break;
        }
    }
    if (best)
        std::erase_if(heap, [&](const PiecePair &p) { return p.lower >= best->upper; });
    std::make_heap(heap.begin(), heap.end(), later);

    const auto push_child = [&](Segment sa, Segment sb, unsigned depth) {
        const auto lower = minkowski_horizontal_lower(sa, control_box(sa), sb, control_box(sb));
        if (!lower)
            return;
        if (best && *lower >= best->upper)
            return;
        offer_overlap(sa, sb);
        if (!best || *lower < best->upper) {
            heap.push_back({*lower, std::move(sa), std::move(sb), depth});
            std::push_heap(heap.begin(), heap.end(), later);
        }
    };

    for (std::size_t steps = 0; !heap.empty() && steps < max_steps && heap.size() < max_active; ++steps) {
        checkpoint();
        if (best && best->upper - heap.front().lower <= tolerance)
            break;
        std::pop_heap(heap.begin(), heap.end(), later);
        PiecePair p = std::move(heap.back());
        heap.pop_back();

        if (p.depth == max_depth) {
            retain_lower(p.lower);
            continue;
        }
        if (segment_y_x_score(p.sa) >= segment_y_x_score(p.sb)) {
            auto [la, ra] = detail::halves(std::move(p.sa));
            push_child(std::move(la), p.sb, p.depth + 1);
            push_child(std::move(ra), std::move(p.sb), p.depth + 1);
        } else {
            auto [lb, rb] = detail::halves(std::move(p.sb));
            push_child(p.sa, std::move(lb), p.depth + 1);
            push_child(std::move(p.sa), std::move(rb), p.depth + 1);
        }
    }

    if (!best)
        return std::nullopt;
    best->lower = heap.empty() ? best->upper : std::min(best->upper, heap.front().lower);
    if (deferred)
        best->lower = std::min(best->lower, *deferred);
    return best;
}

} // namespace glyphometry
