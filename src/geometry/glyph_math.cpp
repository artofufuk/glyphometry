#include <glyphometry/glyph_math.hpp>
#include "area_integral.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace glyphometry {
namespace {

void require_segment(const Segment &s) {
    if (s.size() < 2 || s.size() > 4)
        throw std::invalid_argument("Expected a line, quadratic or cubic segment");
}

Point lerp(const Point &a, const Point &b, const Rational &t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

void require_parameter(const Rational &t, bool open) {
    if (open ? (t <= 0 || t >= 1) : (t < 0 || t > 1))
        throw std::invalid_argument("Bezier parameter outside its range");
}

// Values of one axis at a parameter, and the polynomial of its derivative.
Rational coordinate(const std::vector<Rational> &c, const Rational &t) {
    std::vector<Rational> row = c;
    for (std::size_t n = row.size(); n > 1; --n)
        for (std::size_t i = 0; i + 1 < n; ++i)
            row[i] += (row[i + 1] - row[i]) * t;
    return row[0];
}

std::vector<Rational> axis(const Segment &s, Rational Point::*a) {
    std::vector<Rational> c;
    for (const auto &p : s)
        c.push_back(p.*a);
    return c;
}

// Power coefficients of the derivative: f(t) = c0 + c1 t + c2 t^2.
std::vector<Rational> derivative(const std::vector<Rational> &c) {
    const std::size_t n = c.size() - 1;
    if (n == 1)
        return {c[1] - c[0]};
    if (n == 2)
        return {2 * (c[1] - c[0]), 2 * (c[2] - 2 * c[1] + c[0])};
    // 3 [(1-t)^2 d0 + 2t(1-t) d1 + t^2 d2] with d_i = c_{i+1} - c_i.
    const Rational d0 = c[1] - c[0], d1 = c[2] - c[1], d2 = c[3] - c[2];
    return {3 * d0, 6 * (d1 - d0), 3 * (d0 - 2 * d1 + d2)};
}

Rational polynomial(const std::vector<Rational> &p, const Rational &t) {
    Rational v = 0;
    for (std::size_t i = p.size(); i-- > 0;)
        v = v * t + p[i];
    return v;
}

struct Range {
    Rational lo, hi;
    bool exact = true;
    void include(const Rational &v) {
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
};

// Encloses the values of one axis near a simple root of the derivative
// inside (lo,hi), where the derivative changes sign.
void enclose_root(const std::vector<Rational> &c, const std::vector<Rational> &f, Rational lo, Rational hi,
                  const Rational &tolerance, Range &range) {
    const bool rising = polynomial(f, lo) < 0;
    for (;;) {
        Segment piece;
        for (const auto &v : c)
            piece.push_back({v, 0});
        const auto sub = axis(subsegment(piece, lo, hi), &Point::x);
        const auto [mn, mx] = std::minmax_element(sub.begin(), sub.end());
        if (*mx - *mn <= tolerance) {
            const Rational inner_lo = std::min(sub.front(), sub.back());
            const Rational inner_hi = std::max(sub.front(), sub.back());
            if (*mn < inner_lo || *mx > inner_hi)
                range.exact = false;
            range.include(*mn);
            range.include(*mx);
            return;
        }
        const Rational mid = (lo + hi) / 2, v = polynomial(f, mid);
        if (v == 0) {
            range.include(coordinate(c, mid));
            return;
        }
        if ((v < 0) == rising)
            lo = mid;
        else
            hi = mid;
    }
}

Range axis_range(const std::vector<Rational> &c, const Rational &tolerance) {
    Range r{std::min(c.front(), c.back()), std::max(c.front(), c.back())};
    if (std::all_of(c.begin(), c.end(), [&](const Rational &v) { return r.lo <= v && v <= r.hi; }))
        return r;
    const auto f = derivative(c);
    const auto root = [&](const Rational &t) {
        if (t > 0 && t < 1)
            r.include(coordinate(c, t));
    };
    if (f.size() == 2 || (f.size() == 3 && f[2] == 0)) {
        if (f[1] != 0)
            root(-f[0] / f[1]);
        return r;
    }
    if (f.size() == 1)
        return r;
    const Rational &a = f[2], &b = f[1], &k = f[0];
    const Rational disc = b * b - 4 * a * k;
    if (disc < 0)
        return r;
    // A rational square root gives exact roots.
    const auto num = numerator(disc), den = denominator(disc);
    const auto sn = boost::multiprecision::sqrt(num), sd = boost::multiprecision::sqrt(den);
    if (sn * sn == num && sd * sd == den) {
        const Rational s(sn, sd);
        root((-b - s) / (2 * a));
        root((-b + s) / (2 * a));
        return r;
    }
    // Irrational roots are simple. Isolate each on a side of the vertex.
    std::vector<Rational> cuts{0};
    const Rational vertex = -b / (2 * a);
    if (vertex > 0 && vertex < 1)
        cuts.push_back(vertex);
    cuts.push_back(1);
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
        const Rational fl = polynomial(f, cuts[i]), fh = polynomial(f, cuts[i + 1]);
        if ((fl < 0 && fh > 0) || (fl > 0 && fh < 0))
            enclose_root(c, f, cuts[i], cuts[i + 1], tolerance, r);
    }
    return r;
}

} // namespace

Point evaluate(const Segment &s, const Rational &t) {
    require_segment(s);
    require_parameter(t, false);
    Segment row = s;
    for (std::size_t n = row.size(); n > 1; --n)
        for (std::size_t i = 0; i + 1 < n; ++i)
            row[i] = lerp(row[i], row[i + 1], t);
    return row[0];
}

Point tangent(const Segment &s, const Rational &t) {
    require_segment(s);
    require_parameter(t, false);
    const auto fx = derivative(axis(s, &Point::x)), fy = derivative(axis(s, &Point::y));
    return {polynomial(fx, t), polynomial(fy, t)};
}

std::pair<Segment, Segment> split(const Segment &s, const Rational &t) {
    require_segment(s);
    require_parameter(t, true);
    Segment row = s, left{s.front()}, right{s.back()};
    while (row.size() > 1) {
        for (std::size_t i = 0; i + 1 < row.size(); ++i)
            row[i] = lerp(row[i], row[i + 1], t);
        row.pop_back();
        left.push_back(row.front());
        right.push_back(row.back());
    }
    std::reverse(right.begin(), right.end());
    return {left, right};
}

Segment subsegment(const Segment &s, const Rational &lo, const Rational &hi) {
    require_segment(s);
    if (lo < 0 || hi > 1 || lo >= hi)
        throw std::invalid_argument("Expected 0 <= lo < hi <= 1");
    Segment head = hi == 1 ? s : split(s, hi).first;
    return lo == 0 ? head : split(head, lo / hi).second;
}

Segment elevate(const Segment &s) {
    require_segment(s);
    if (s.size() == 4)
        throw std::invalid_argument("A cubic has no elevation in an outline");
    const std::size_t n = s.size() - 1;
    Segment e{s.front()};
    for (std::size_t i = 1; i <= n; ++i) {
        const Rational w(i, n + 1);
        e.push_back(lerp(s[i], s[i - 1], w));
    }
    e.push_back(s.back());
    return e;
}

Segment reversed(const Segment &s) { return {s.rbegin(), s.rend()}; }

Contour reversed(const Contour &c) {
    Contour r;
    for (auto it = c.rbegin(); it != c.rend(); ++it)
        r.push_back(reversed(*it));
    return r;
}

Outline reversed(const Outline &o) {
    Outline r = o;
    for (auto &c : r.contours)
        c = reversed(c);
    return r;
}

Segment transformed(const Segment &s, const Affine &map) {
    Segment r = s;
    for (auto &p : r)
        p = map.apply(p);
    return r;
}

Contour transformed(const Contour &c, const Affine &map) {
    Contour r = c;
    for (auto &s : r)
        s = transformed(s, map);
    return r;
}

Outline transformed(const Outline &o, const Affine &map) {
    Outline r = o;
    for (auto &c : r.contours)
        c = transformed(c, map);
    return r;
}

Contour simplified(const Contour &c) {
    Contour out;
    const auto all_same = [](const Segment &s) {
        for (std::size_t i = 1; i < s.size(); ++i)
            if (s[i] != s.front())
                return false;
        return true;
    };
    const auto monotone_collinear = [](const Segment &s) {
        if (s.size() <= 2)
            return false;
        const Point d{s.back().x - s.front().x, s.back().y - s.front().y};
        const Rational len2 = d.x * d.x + d.y * d.y;
        if (len2 == 0)
            return false;
        Rational prev = 0;
        for (std::size_t i = 1; i + 1 < s.size(); ++i) {
            const Point v{s[i].x - s.front().x, s[i].y - s.front().y};
            if (d.x * v.y - d.y * v.x != 0)
                return false;
            const Rational proj = d.x * v.x + d.y * v.y;
            if (proj < prev || proj > len2)
                return false;
            prev = proj;
        }
        return true;
    };
    const auto same_dir_lines = [](const Segment &a, const Segment &b) {
        if (a.size() != 2 || b.size() != 2)
            return false;
        const Point u{a[1].x - a[0].x, a[1].y - a[0].y};
        const Point v{b[1].x - b[0].x, b[1].y - b[0].y};
        return u.x * v.y - u.y * v.x == 0 && u.x * v.x + u.y * v.y > 0;
    };
    for (const auto &seg : c) {
        if (seg.size() < 2 || seg.size() > 4)
            throw std::invalid_argument("Expected a line, quadratic or cubic segment");
        if (all_same(seg))
            continue;
        Segment s = monotone_collinear(seg) ? Segment{seg.front(), seg.back()} : seg;
        if (!out.empty() && same_dir_lines(out.back(), s))
            out.back()[1] = s[1];
        else
            out.push_back(std::move(s));
    }
    while (out.size() > 2 && same_dir_lines(out.back(), out.front())) {
        out.front()[0] = out.back()[0];
        out.pop_back();
    }
    return out;
}

Outline simplified(const Outline &o) {
    Outline r = o;
    r.contours.clear();
    for (const auto &c : o.contours) {
        Contour s = simplified(c);
        if (!s.empty())
            r.contours.push_back(std::move(s));
    }
    return r;
}

Rational signed_area(const Contour &c) {
    Rational sum = 0;
    detail::for_area_pairs(c, [&](std::size_t s, std::size_t i, std::size_t j, unsigned weight) {
        sum += weight * detail::area_cross(c[s][i], c[s][j]);
    });
    return sum / detail::area_scale;
}

Rational signed_area(const Outline &o) {
    Rational sum = 0;
    for (const auto &c : o.contours)
        sum += signed_area(c);
    return sum;
}

int orientation(const Contour &c) {
    const auto a = signed_area(c);
    return a > 0 ? 1 : a < 0 ? -1 : 0;
}

std::optional<Outline> with_direction(const Outline &outline, Direction direction) {
    Outline r = outline;
    std::erase_if(r.contours, [](const Contour &c) { return c.empty(); });
    const auto fill = fill_moments(r);
    if (fill.stop != FillStop::complete)
        return std::nullopt;
    const int filled = direction == Direction::truetype ? -1 : 1;
    for (std::size_t i = 0; i < r.contours.size(); ++i) {
        int depth = 0;
        for (int p = fill.parent[i]; p >= 0; p = fill.parent[static_cast<std::size_t>(p)])
            ++depth;
        const int want = depth % 2 ? -filled : filled;
        if (orientation(r.contours[i]) != want)
            r.contours[i] = reversed(r.contours[i]);
    }
    return r;
}

std::optional<Bounds> bounds(const Outline &outline, const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Bounds tolerance must be positive");
    std::optional<Bounds> b;
    for (const auto &c : outline.contours)
        for (const auto &s : c) {
            require_segment(s);
            const auto x = axis_range(axis(s, &Point::x), tolerance);
            const auto y = axis_range(axis(s, &Point::y), tolerance);
            if (!b) {
                b = Bounds{x.lo, y.lo, x.hi, y.hi, x.exact && y.exact};
                continue;
            }
            b->xmin = std::min(b->xmin, x.lo);
            b->xmax = std::max(b->xmax, x.hi);
            b->ymin = std::min(b->ymin, y.lo);
            b->ymax = std::max(b->ymax, y.hi);
            b->exact = b->exact && x.exact && y.exact;
        }
    return b;
}

std::optional<MassProperties> mass_properties(const Outline &outline) {
    const auto fill = fill_moments(outline);
    if (fill.stop != FillStop::complete || fill.moments.area == 0)
        return std::nullopt;
    const auto &m = fill.moments;
    MassProperties p;
    p.area = m.area;
    p.centroid = {m.moment_x / m.area, m.moment_y / m.area};
    p.xx = m.moment_xx - m.moment_x * p.centroid.x;
    p.yy = m.moment_yy - m.moment_y * p.centroid.y;
    p.xy = m.moment_xy - m.moment_x * p.centroid.y;
    return p;
}

double principal_angle(const MassProperties &p) {
    const double xx = p.xx.convert_to<double>(), yy = p.yy.convert_to<double>(), xy = p.xy.convert_to<double>();
    return 0.5 * std::atan2(2 * xy, xx - yy);
}

} // namespace glyphometry
