#include <glyphometry/glyph_math.hpp>
#include "polynomial.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <cmath>
#include <numbers>
#include <tuple>
#include <stdexcept>

namespace glyphometry {
namespace {

using boost::multiprecision::cpp_int;

void require_segment(const Segment &s) {
    if (s.size() < 2 || s.size() > 4)
        throw std::invalid_argument("Expected a line, quadratic or cubic segment");
}

// Pairing and interpolation both operate directly on design coordinates.
const char *master_coordinate_error(const Outline &a, const Outline &b) {
    if (!a.units_per_em || !b.units_per_em)
        return "units per em must be positive";
    if (a.units_per_em != b.units_per_em)
        return "different units per em";
    if (a.frame.empty() || b.frame.empty())
        return "empty coordinate frame";
    if (a.frame != b.frame)
        return "different coordinate frames";
    return nullptr;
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

// The sign of p just after t when after is true, otherwise just before.
int side_sign(detail::Polynomial p, const Rational &t, bool after) {
    for (int order = 0; !detail::is_zero(p); ++order) {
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
    if (detail::is_zero(p))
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

// The work budget is shared across a whole query. Every unrefined piece
// still contributes its chord and control polygon, including pending siblings.
constexpr std::size_t max_length_splits = 65536;

void length(const Segment &s, const Rational &budget, unsigned depth, LengthInterval &sum,
            std::size_t &splits) {
    const auto chord = root(norm2(minus(s.back(), s.front())));
    LengthInterval polygon{0, 0};
    for (std::size_t i = 0; i + 1 < s.size(); ++i) {
        const auto r = root(norm2(minus(s[i + 1], s[i])));
        polygon.lower += r.lower;
        polygon.upper += r.upper;
    }
    if (s.size() == 2 || polygon.upper - chord.lower <= budget || depth >= 24 || splits == 0) {
        sum.lower += chord.lower;
        sum.upper += s.size() == 2 ? chord.upper : polygon.upper;
        return;
    }
    --splits;
    const auto [l, r] = split(s, Rational(1, 2));
    length(l, budget / 2, depth + 1, sum, splits);
    length(r, budget / 2, depth + 1, sum, splits);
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

const char *name(Join kind) {
    switch (kind) {
    case Join::curvature_continuous: return "curvature_continuous";
    case Join::smooth: return "smooth";
    case Join::corner: return "corner";
    case Join::cusp: return "cusp";
    }
    return "unknown";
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

OutlineExtremaSplit with_extrema(const Outline &outline) {
    OutlineExtremaSplit result;
    result.outline.units_per_em = outline.units_per_em;
    result.outline.frame = outline.frame;
    for (const auto &c : outline.contours) {
        auto s = with_extrema(c);
        result.outline.contours.push_back(std::move(s.contour));
        result.added += s.added;
        result.unresolved += s.unresolved;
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
    const auto c = detail::subtract(detail::multiply(dx, detail::derivative(dy)), detail::multiply(dy, detail::derivative(dx)));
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
                    // A triangle of collinear controls has no interior. The
                    // sign test below would accept any q on their line, even
                    // far outside the controls, and pin the bound at zero;
                    // the chords cover such a triangle instead.
                    if (cross(minus(s[j], s[i]), minus(s[k], s[i])) == 0)
                        continue;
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
    auto splits = max_length_splits;
    length(s, tolerance / 2, 0, sum, splits);
    return sum;
}

LengthInterval arc_length(const Outline &o, const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Length tolerance must be positive");
    auto splits = max_length_splits;
    std::size_t n = 0;
    for (const auto &c : o.contours)
        n += c.size();
    LengthInterval sum;
    for (const auto &c : o.contours)
        for (const auto &s : c) {
            require_segment(s);
            length(s, tolerance / n / 2, 0, sum, splits);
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

namespace {

// The quadratic through the meeting point of the end tangents of a cubic
// piece, when that point lies ahead of both ends.
std::optional<Point> tangent_control(const Segment &p) {
    Point d0 = minus(p[1], p[0]), d3 = minus(p[3], p[2]);
    if (zero(d0))
        d0 = minus(p[2], p[0]);
    if (zero(d3))
        d3 = minus(p[3], p[1]);
    const Rational det = cross(d0, d3);
    if (det == 0)
        return std::nullopt;
    const Point chord = minus(p[3], p[0]);
    const Rational a = cross(chord, d3) / det, b = cross(d0, chord) / det;
    if (a <= 0 || b <= 0)
        return std::nullopt;
    return Point{p[0].x + a * d0.x, p[0].y + a * d0.y};
}

// max(|D1|, |D2|)^2 for the cubic piece and the quadratic with control q.
Rational elevated_gap2(const Segment &p, const Point &q) {
    const Point e1{(p[0].x + 2 * q.x) / 3, (p[0].y + 2 * q.y) / 3};
    const Point e2{(2 * q.x + p[3].x) / 3, (2 * q.y + p[3].y) / 3};
    return std::max(norm2(minus(p[1], e1)), norm2(minus(p[2], e2)));
}

} // namespace

std::optional<Contour> to_smooth_quadratics(const Contour &c, const Rational &tolerance, unsigned max_pieces) {
    if (tolerance <= 0)
        throw std::invalid_argument("Approximation tolerance must be positive");
    const Rational allowed = tolerance * tolerance;
    Contour r;
    for (const auto &s : c) {
        require_segment(s);
        if (s.size() < 4) {
            r.push_back(s);
            continue;
        }
        const auto f = inflections(s);
        // Cuts at exact inflections, and at the middle of enclosed ones,
        // which only approximately separate the arcs.
        std::vector<std::pair<Rational, bool>> at;
        for (const auto &t : f.exact)
            at.push_back({t, true});
        for (const auto &i : f.enclosed)
            at.push_back({(i[0] + i[1]) / 2, false});
        std::sort(at.begin(), at.end());
        std::vector<Rational> params;
        for (const auto &[t, exact] : at)
            params.push_back(t);
        const auto parts = cut(s, params);
        for (std::size_t pi = 0; pi < parts.size(); ++pi) {
            const auto &part = parts[pi];
            const bool loose_start = pi > 0 && !at[pi - 1].second;
            const bool loose_end = pi + 1 < parts.size() && !at[pi].second;
            // Bisect until every piece fits. The bound compares the cubic with
            // the elevated quadratic at equal parameters, so beside an
            // inflection it only shrinks linearly; halving reaches it in a
            // few steps where an even split would need hundreds of pieces.
            std::vector<Segment> quads;
            bool failed = false;
            const auto fit = [&](const auto &self, const Segment &p, bool first, bool last) -> void {
                if (failed)
                    return;
                auto q = tangent_control(p);
                // Only a piece next to an approximate cut may lose its tangents.
                if (!q && ((first && loose_start) || (last && loose_end)))
                    q = Point{(3 * p[1].x + 3 * p[2].x - p[0].x - p[3].x) / 4,
                              (3 * p[1].y + 3 * p[2].y - p[0].y - p[3].y) / 4};
                if (q && elevated_gap2(p, *q) <= allowed) {
                    quads.push_back({p[0], *q, p[3]});
                    return;
                }
                if (quads.size() + 2 > max_pieces) {
                    failed = true;
                    return;
                }
                const auto [left, right] = split(p, Rational(1, 2));
                self(self, left, first, false);
                self(self, right, false, last);
            };
            fit(fit, part, true, true);
            if (failed || quads.size() > max_pieces)
                return std::nullopt;
            r.insert(r.end(), quads.begin(), quads.end());
        }
    }
    return r;
}

Compatibility compatibility(const Outline &a, const Outline &b) {
    Compatibility r;
    const auto fail = [&](std::string why) {
        r.compatible = false;
        r.problem = std::move(why);
        return r;
    };
    if (const auto *error = master_coordinate_error(a, b))
        return fail(error);
    if (a.contours.size() != b.contours.size())
        return fail("contour count " + std::to_string(a.contours.size()) + " and " + std::to_string(b.contours.size()));
    for (std::size_t i = 0; i < a.contours.size(); ++i) {
        const auto &ca = a.contours[i], &cb = b.contours[i];
        if (ca.size() != cb.size())
            return fail("contour " + std::to_string(i) + " has " + std::to_string(ca.size()) + " and " +
                        std::to_string(cb.size()) + " segments");
        for (std::size_t j = 0; j < ca.size(); ++j) {
            if (ca[j].size() < 2 || ca[j].size() > 4 || cb[j].size() < 2 || cb[j].size() > 4)
                return fail("invalid segment at contour " + std::to_string(i) + " segment " + std::to_string(j));
            if (ca[j].size() != cb[j].size())
                return fail("contour " + std::to_string(i) + " segment " + std::to_string(j) +
                            " has degree " + std::to_string(ca[j].size() - 1) + " and " +
                            std::to_string(cb[j].size() - 1));
        }
        if (orientation(ca) != orientation(cb))
            r.direction_flips.push_back(i);
    }
    return r;
}

namespace {
Point node_mean(const Contour &c) {
    Point m;
    for (const auto &seg : c) {
        m.x += seg.front().x;
        m.y += seg.front().y;
    }
    const Rational n(static_cast<long long>(c.size()));
    return {m.x / n, m.y / n};
}

std::size_t control_count(const Contour &c) {
    std::size_t n = 0;
    for (const auto &seg : c)
        n += seg.size() - 1;
    return n;
}

struct ContourFit {
    Contour contour;
    Rational cost{};
    std::size_t shift = 0;
    bool flipped = false;
};

// Best rotation, and reversal on an orientation mismatch, of b onto a.
std::optional<ContourFit> fit_contour(const Contour &a, const Contour &b) {
    if (a.size() != b.size() || a.empty())
        return std::nullopt;
    const int oa = orientation(a), ob = orientation(b);
    const bool flip = oa != 0 && ob != 0 && oa != ob;
    const Contour base = flip ? reversed(b) : b;
    const Point ma = node_mean(a), mb = node_mean(base);
    std::optional<ContourFit> best;
    for (std::size_t k = 0; k < base.size(); ++k) {
        bool same = true;
        for (std::size_t j = 0; j < a.size() && same; ++j)
            same = a[j].size() == base[(j + k) % base.size()].size();
        if (!same)
            continue;
        Rational cost = 0;
        for (std::size_t j = 0; j < a.size(); ++j) {
            const auto &sa = a[j], &sb = base[(j + k) % base.size()];
            // The end of a segment is the start of the next, so skip it.
            for (std::size_t q = 0; q + 1 < sa.size(); ++q) {
                const Rational dx = (sa[q].x - ma.x) - (sb[q].x - mb.x);
                const Rational dy = (sa[q].y - ma.y) - (sb[q].y - mb.y);
                cost += dx * dx + dy * dy;
            }
        }
        if (!best || cost < best->cost)
            best = ContourFit{{}, cost, k, flip};
    }
    if (best) {
        best->contour.assign(base.begin() + static_cast<std::ptrdiff_t>(best->shift), base.end());
        best->contour.insert(best->contour.end(), base.begin(),
                             base.begin() + static_cast<std::ptrdiff_t>(best->shift));
    }
    return best;
}

Point outline_mean(const Outline &o) {
    Point m;
    std::size_t n = 0;
    for (const auto &c : o.contours)
        for (const auto &seg : c) {
            require_segment(seg);
            m.x += seg.front().x;
            m.y += seg.front().y;
            ++n;
        }
    if (n == 0)
        return m;
    const Rational d(static_cast<long long>(n));
    return {m.x / d, m.y / d};
}

// Exact minimum cost perfect assignment (Hungarian method, O(n^3)). cost[i][j]
// is empty for forbidden pairs. Returns the column of each row, or nothing
// when every perfect assignment uses a forbidden pair.
std::optional<std::vector<std::size_t>> assign(const std::vector<std::vector<std::optional<Rational>>> &cost) {
    const std::size_t n = cost.size();
    // A forbidden pair costs more than any assignment of allowed pairs.
    Rational big = 1;
    for (const auto &row : cost)
        for (const auto &c : row)
            if (c)
                big += *c;
    const auto at = [&](std::size_t i, std::size_t j) { return cost[i][j] ? *cost[i][j] : big; };
    std::vector<Rational> u(n + 1), v(n + 1);
    std::vector<std::size_t> p(n + 1, 0), way(n + 1, 0);
    for (std::size_t i = 1; i <= n; ++i) {
        p[0] = i;
        std::size_t j0 = 0;
        std::vector<std::optional<Rational>> minv(n + 1);
        std::vector<bool> used(n + 1, false);
        do {
            used[j0] = true;
            const std::size_t i0 = p[j0];
            std::optional<Rational> delta;
            std::size_t j1 = 0;
            for (std::size_t j = 1; j <= n; ++j)
                if (!used[j]) {
                    const Rational cur = at(i0 - 1, j - 1) - u[i0] - v[j];
                    if (!minv[j] || cur < *minv[j]) {
                        minv[j] = cur;
                        way[j] = j0;
                    }
                    if (!delta || *minv[j] < *delta) {
                        delta = minv[j];
                        j1 = j;
                    }
                }
            for (std::size_t j = 0; j <= n; ++j)
                if (used[j]) {
                    u[p[j]] += *delta;
                    v[j] -= *delta;
                } else {
                    *minv[j] -= *delta;
                }
            j0 = j1;
        } while (p[j0] != 0);
        do {
            const std::size_t j1 = way[j0];
            p[j0] = p[j1];
            j0 = j1;
        } while (j0 != 0);
    }
    std::vector<std::size_t> column(n);
    for (std::size_t j = 1; j <= n; ++j)
        column[p[j] - 1] = j - 1;
    for (std::size_t i = 0; i < n; ++i)
        if (!cost[i][column[i]])
            return std::nullopt;
    return column;
}
} // namespace

std::optional<MasterMatch> match_masters(const Outline &a, const Outline &b) {
    const std::size_t n = a.contours.size();
    if (master_coordinate_error(a, b) || n != b.contours.size())
        return std::nullopt;
    const Point ga = outline_mean(a), gb = outline_mean(b);
    std::vector<std::vector<std::optional<ContourFit>>> fits(n, std::vector<std::optional<ContourFit>>(n));
    std::vector<std::vector<std::optional<Rational>>> cost(n, std::vector<std::optional<Rational>>(n));
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = 0; j < n; ++j) {
            const auto &ca = a.contours[i], &cb = b.contours[j];
            if (ca.empty() || cb.empty()) {
                if (ca.empty() && cb.empty())
                    cost[i][j] = Rational(0);
                continue;
            }
            fits[i][j] = fit_contour(ca, cb);
            if (!fits[i][j])
                continue;
            const Point pa = node_mean(ca), pb = node_mean(cb);
            const Rational dx = (pa.x - ga.x) - (pb.x - gb.x), dy = (pa.y - ga.y) - (pb.y - gb.y);
            const Rational weight(static_cast<long long>(control_count(ca)));
            cost[i][j] = fits[i][j]->cost + weight * (dx * dx + dy * dy);
        }
    // Prefer the original order on ties: check whether it is already optimal.
    std::optional<std::vector<std::size_t>> column;
    bool identity_ok = true;
    Rational identity_cost = 0;
    for (std::size_t i = 0; i < n && identity_ok; ++i) {
        identity_ok = cost[i][i].has_value();
        if (identity_ok)
            identity_cost += *cost[i][i];
    }
    column = assign(cost);
    if (!column)
        return std::nullopt;
    if (identity_ok) {
        Rational best = 0;
        for (std::size_t i = 0; i < n; ++i)
            best += *cost[i][(*column)[i]];
        if (identity_cost <= best)
            for (std::size_t i = 0; i < n; ++i)
                (*column)[i] = i;
    }
    MasterMatch r;
    r.outline.units_per_em = b.units_per_em;
    r.outline.frame = b.frame;
    r.order = *column;
    for (std::size_t i = 0; i < n; ++i) {
        const auto &fit = fits[i][r.order[i]];
        if (!fit) { // both contours empty
            r.outline.contours.push_back(b.contours[r.order[i]]);
            continue;
        }
        if (fit->flipped)
            r.reversed.push_back(i);
        if (fit->shift != 0)
            r.rotated.push_back(i);
        r.outline.contours.push_back(fit->contour);
    }
    return r;
}

std::optional<Outline> interpolate(const Outline &a, const Outline &b, const Rational &t) {
    if (!compatibility(a, b).compatible)
        return std::nullopt;
    Outline r = a;
    for (std::size_t i = 0; i < r.contours.size(); ++i)
        for (std::size_t j = 0; j < r.contours[i].size(); ++j)
            for (std::size_t k = 0; k < r.contours[i][j].size(); ++k) {
                auto &p = r.contours[i][j][k];
                const auto &q = b.contours[i][j][k];
                p = {p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
            }
    return r;
}

std::vector<Rational> unsafe_instances(const Outline &a, const Outline &b, unsigned steps) {
    if (steps == 0)
        throw std::invalid_argument("Expected at least one interpolation step");
    std::vector<Rational> bad;
    for (unsigned k = 0;; ++k) {
        const Rational t(k, steps);
        const auto o = interpolate(a, b, t);
        if (!o)
            throw std::invalid_argument("Masters are not compatible");
        if (fill_moments(*o).stop != FillStop::complete)
            bad.push_back(t);
        if (k == steps)
            break; // The last sample can be UINT_MAX.
    }
    return bad;
}

std::optional<Outline> to_quadratics(const Outline &o, const Rational &tolerance, unsigned max_pieces) {
    if (tolerance <= 0)
        throw std::invalid_argument("Approximation tolerance must be positive");
    Outline r = o;
    for (auto &c : r.contours) {
        auto q = to_quadratics(c, tolerance, max_pieces);
        if (!q)
            return std::nullopt;
        c = std::move(*q);
    }
    return r;
}

std::optional<Outline> to_smooth_quadratics(const Outline &o, const Rational &tolerance, unsigned max_pieces) {
    if (tolerance <= 0)
        throw std::invalid_argument("Approximation tolerance must be positive");
    Outline r = o;
    for (auto &c : r.contours) {
        auto q = to_smooth_quadratics(c, tolerance, max_pieces);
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

std::vector<NodeMetric> contour_metrics(const Contour &c, std::size_t contour_index) {
    std::vector<NodeMetric> result;
    if (c.empty())
        return result;
    const auto js = joins(c);
    const std::size_t n = c.size();
    result.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t prev_idx = (i + n - 1) % n;
        const auto &a = c[prev_idx];
        const auto &b = c[i];
        NodeMetric m;
        m.contour = contour_index;
        m.segment = i;
        m.position = b.front();
        m.join = js[prev_idx];

        Point in{}, out{};
        for (std::size_t k = a.size() - 1; k-- > 0 && zero(in);)
            in = minus(a.back(), a[k]);
        for (std::size_t k = 1; k < b.size() && zero(out); ++k)
            out = minus(b[k], b.front());

        if (!zero(in) && !zero(out)) {
            const double ix = in.x.convert_to<double>(), iy = in.y.convert_to<double>();
            const double ox = out.x.convert_to<double>(), oy = out.y.convert_to<double>();
            const double cr = ix * oy - iy * ox;
            const double dt = ix * ox + iy * oy;
            m.turn_angle_deg = std::atan2(cr, dt) * (180.0 / std::numbers::pi);
        }

        const auto ka = curvature(a, 1);
        const auto kb = curvature(b, 0);
        m.curvature_in = ka.speed2 != 0 ? ka.value() : 0.0;
        m.curvature_out = kb.speed2 != 0 ? kb.value() : 0.0;

        if (a.size() > 2) {
            const double dx = (a.back().x - a[a.size() - 2].x).convert_to<double>();
            const double dy = (a.back().y - a[a.size() - 2].y).convert_to<double>();
            m.handle_in = std::hypot(dx, dy);
        }
        if (b.size() > 2) {
            const double dx = (b[1].x - b.front().x).convert_to<double>();
            const double dy = (b[1].y - b.front().y).convert_to<double>();
            m.handle_out = std::hypot(dx, dy);
        }

        result.push_back(m);
    }
    return result;
}

std::vector<HorizontalSpan> horizontal_spans(const Outline &outline, const Rational &y,
                                             const Rational &tolerance) {
    const auto xs = crossings(outline, y, tolerance);
    std::vector<HorizontalSpan> spans;
    int winding = 0;
    bool inside = false;
    double start_x = 0.0;
    for (const auto &cr : xs) {
        if (cr.direction == 0)
            continue;
        const double x_mid = 0.5 * (cr.x_lower.convert_to<double>() + cr.x_upper.convert_to<double>());
        const int next_w = winding + cr.direction;
        const bool next_in = (next_w != 0);
        if (!inside && next_in) {
            start_x = x_mid;
        } else if (inside && !next_in) {
            if (x_mid > start_x)
                spans.push_back({start_x, x_mid});
        }
        winding = next_w;
        inside = next_in;
    }
    return spans;
}

OutlineDiagnostics diagnose(const Outline &outline, const Rational &tolerance) {
    OutlineDiagnostics d;
    d.bbox = bounds(outline, tolerance);
    d.mass = mass_properties(outline);
    d.perimeter = arc_length(outline, Rational(1, 16));

    for (std::size_t ci = 0; ci < outline.contours.size(); ++ci) {
        const auto &c = outline.contours[ci];
        if (c.empty())
            continue;
        const auto metrics = contour_metrics(c, ci);
        for (const auto &m : metrics) {
            switch (m.join) {
            case Join::curvature_continuous: ++d.g2_count; break;
            case Join::smooth: ++d.smooth_count; break;
            case Join::corner: ++d.corner_count; break;
            case Join::cusp: ++d.cusp_count; break;
            }
            d.nodes.push_back(m);
        }
        for (const auto &s : c) {
            const auto ex = extrema(s, tolerance);
            for (const auto &t : ex.exact)
                d.off_node_extrema.push_back(evaluate(s, t));
            for (const auto &iv : ex.enclosed)
                d.off_node_extrema.push_back(evaluate(s, (iv[0] + iv[1]) / 2));

            const auto inf = inflections(s, tolerance);
            for (const auto &t : inf.exact)
                d.inflections.push_back(evaluate(s, t));
            for (const auto &iv : inf.enclosed)
                d.inflections.push_back(evaluate(s, (iv[0] + iv[1]) / 2));

            if (s.size() == 4) {
                const auto si = self_intersection(s, tolerance);
                if (si.kind == SelfIntersection::Kind::loop || si.kind == SelfIntersection::Kind::cusp) {
                    d.self_intersections.push_back(
                        {(si.lower.x + si.upper.x) / 2, (si.lower.y + si.upper.y) / 2});
                }
            }
        }
    }
    return d;
}

std::vector<RayCrossing> ray_crossings(const Outline &outline, const Point &origin, const Point &direction,
                                       const Rational &tolerance) {
    if (direction.x == 0 && direction.y == 0)
        throw std::invalid_argument("Ray direction must be nonzero");
    if (tolerance <= 0)
        throw std::invalid_argument("Tolerance must be positive");

    const Rational d2 = direction.x * direction.x + direction.y * direction.y;
    // OpenType affine order: (xx*x + yx*y + dx, xy*x + yy*y + dy).
    const Affine map{
        direction.x,
        -direction.y,
        direction.y,
        direction.x,
        -(direction.x * origin.x + direction.y * origin.y),
        direction.y * origin.x - direction.x * origin.y
    };
    const Outline mapped = transformed(outline, map);
    const auto xs = crossings(mapped, Rational(0), tolerance);

    std::vector<RayCrossing> result;
    result.reserve(xs.size());
    for (const auto &cr : xs) {
        result.push_back({
            cr.contour,
            cr.segment,
            cr.t_lower,
            cr.t_upper,
            cr.x_lower / d2,
            cr.x_upper / d2,
            cr.direction
        });
    }
    return result;
}

std::vector<RayCrossing> vertical_crossings(const Outline &outline, const Rational &x,
                                            const Rational &tolerance) {
    return ray_crossings(outline, Point{x, 0}, Point{0, 1}, tolerance);
}

std::vector<VerticalSpan> vertical_spans(const Outline &outline, const Rational &x,
                                         const Rational &tolerance) {
    const auto ys = vertical_crossings(outline, x, tolerance);
    std::vector<VerticalSpan> spans;
    int winding = 0;
    bool inside = false;
    double start_y = 0.0;
    for (const auto &cr : ys) {
        if (cr.direction == 0)
            continue;
        const double y_mid = 0.5 * (cr.s_lower.convert_to<double>() + cr.s_upper.convert_to<double>());
        const int next_w = winding + cr.direction;
        const bool next_in = (next_w != 0);
        if (!inside && next_in) {
            start_y = y_mid;
        } else if (inside && !next_in) {
            if (y_mid > start_y)
                spans.push_back({start_y, y_mid});
        }
        winding = next_w;
        inside = next_in;
    }
    return spans;
}

std::optional<std::array<Rational, 2>> parameter_at_arc_length(const Segment &segment,
                                                               const Rational &target_length,
                                                               const Rational &tolerance) {
    require_segment(segment);
    if (tolerance <= 0)
        throw std::invalid_argument("Tolerance must be positive");
    if (target_length < 0)
        return std::nullopt;
    if (target_length == 0)
        return std::array<Rational, 2>{Rational(0), Rational(0)};

    using Interval = std::array<Rational, 2>;
    Rational lo = 0, hi = 1;
    if (segment.size() == 2) {
        // Compare squared lengths exactly, even for irrational line lengths.
        const Rational d2 = norm2(minus(segment.back(), segment.front()));
        const Rational target2 = target_length * target_length;
        if (target2 > d2) return std::nullopt;
        if (target2 == d2) return Interval{1, 1};
        for (unsigned i = 0; i < 512 && hi - lo > tolerance; ++i) {
            const Rational mid = (lo + hi) / 2;
            const Rational m2 = mid * mid * d2;
            if (m2 == target2) return Interval{mid, mid};
            (m2 < target2 ? lo : hi) = mid;
        }
        if (hi - lo > tolerance) return std::nullopt;
        return Interval{lo, hi};
    }

    auto splits = max_length_splits;
    Rational error = std::min<Rational>(target_length / 16, Rational(1, 1024));
    // First prove existence. A target inside a length enclosure might
    // still exceed the actual length.
    for (;;) {
        LengthInterval total;
        length(segment, error, 0, total, splits);
        if (target_length > total.upper) return std::nullopt;
        if (target_length <= total.lower) break;
        if (!splits || total.upper - total.lower > 2 * error) return std::nullopt;
        error /= 4;
    }

    // Two probes allow progress even when one is exactly the inverse.
    // Only a proved inequality may discard part of the parameter range.
    for (unsigned i = 0; i < 256 && hi - lo > tolerance; ++i) {
        const Rational third = (hi - lo) / 3;
        bool reduced = false;
        for (const auto &t : Interval{lo + third, hi - third}) {
            LengthInterval prefix;
            length(split(segment, t).first, error, 0, prefix, splits);
            if (prefix.upper <= target_length) {
                lo = t;
                reduced = true;
            }
            if (prefix.lower >= target_length) {
                hi = t;
                reduced = true;
                break;
            }
        }
        if (!reduced) {
            if (!splits) return std::nullopt;
            error /= 4;
        }
    }
    if (hi - lo > tolerance) return std::nullopt;
    return Interval{lo, hi};
}

std::vector<Point> sample_by_arc_length(const Contour &contour, std::size_t count,
                                        const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Tolerance must be positive");
    std::vector<Point> pts;
    if (contour.empty() || count == 0)
        return pts;

    std::vector<Rational> seg_lengths;
    seg_lengths.reserve(contour.size());
    Rational total = 0;
    const Rational len_tol = std::min(tolerance, Rational(1, 256));
    for (const auto &s : contour) {
        require_segment(s);
        const auto li = arc_length(s, len_tol);
        const Rational l = (li.lower + li.upper) / 2;
        seg_lengths.push_back(l);
        total += l;
    }

    pts.reserve(count);
    pts.push_back(contour.front().front());
    if (count == 1 || total == 0)
        return pts;

    std::size_t seg_idx = 0;
    Rational accum = 0;
    for (std::size_t k = 1; k < count; ++k) {
        const Rational target = total * Rational(k, count);
        while (seg_idx + 1 < contour.size() && accum + seg_lengths[seg_idx] < target) {
            accum += seg_lengths[seg_idx];
            ++seg_idx;
        }
        const Rational local_s = std::max<Rational>(0, target - accum);
        if (const auto t_iv = parameter_at_arc_length(contour[seg_idx], local_s, tolerance)) {
            pts.push_back(evaluate(contour[seg_idx], ((*t_iv)[0] + (*t_iv)[1]) / 2));
        } else {
            pts.push_back(contour[seg_idx].back());
        }
    }
    return pts;
}

std::optional<OverlapMetrics> overlap_metrics(const Outline &a, const Outline &b,
                                              const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Tolerance must be positive");

    if (a.units_per_em != b.units_per_em || a.frame != b.frame ||
        !a.units_per_em || a.frame.empty())
        return std::nullopt;
    const auto left = fill_moments(a);
    const auto right = fill_moments(b);
    if (left.stop != FillStop::complete || right.stop != FillStop::complete)
        return std::nullopt;

    OverlapMetrics m;
    m.area_a = left.moments.area;
    m.area_b = right.moments.area;
    if (m.area_a > 0 && m.area_b > 0) {
        const auto intersection = combine(a, b, BooleanOp::intersect, Direction::truetype, tolerance);
        if (!intersection)
            return std::nullopt;
        const auto fill = fill_moments(*intersection);
        if (fill.stop != FillStop::complete || fill.moments.area > std::min(m.area_a, m.area_b))
            return std::nullopt;
        m.intersection_area = fill.moments.area;
    }
    const Rational sum = m.area_a + m.area_b;
    m.union_area = sum - m.intersection_area;
    m.symmetric_difference_area = m.union_area - m.intersection_area;
    // Divide before narrowing. Both areas may exceed the double range.
    m.iou = m.union_area == 0 ? 1.0 : (m.intersection_area / m.union_area).convert_to<double>();
    m.dice = sum == 0 ? 1.0 : (2 * m.intersection_area / sum).convert_to<double>();
    return m;
}

} // namespace glyphometry
