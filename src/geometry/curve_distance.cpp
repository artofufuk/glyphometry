#include <glyphometry/glyph_math.hpp>

#include "bezier_split.hpp"
#include "polynomial.hpp"
#include "segment_math.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace glyphometry {

using namespace detail;

namespace {

using boost::multiprecision::cpp_int;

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
                best = std::min(best, closest_on_chord(p, sb[k], sb[l]).distance2);
    for (const auto &q : sb)
        for (std::size_t i = 0; i < sa.size(); ++i)
            for (std::size_t j = i + 1; j < sa.size(); ++j)
                best = std::min(best, closest_on_chord(q, sa[i], sa[j]).distance2);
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
        const auto near = closest_on_chord(a0, b0, b1);
        if (near.distance2 == 0)
            return std::pair{Rational(0), near.t};
        return std::nullopt;
    }
    if (len_b2 == 0) {
        const auto near = closest_on_chord(b0, a0, a1);
        if (near.distance2 == 0)
            return std::pair{near.t, Rational(0)};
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

// A point of an outline with its place on it.
struct Place {
    std::size_t contour, segment;
    Rational t;
    Point point;
};

OutlineDistance between(const Place &a, const Place &b) {
    const auto d2 = norm2(minus(a.point, b.point));
    return {a.contour, a.segment, a.t, a.point, b.contour, b.segment, b.t, b.point, 0, d2, 0, 0, false};
}

bool is_constant_segment(const Segment &s) {
    return std::all_of(s.begin() + 1, s.end(), [&](const Point &p) { return p == s.front(); });
}

// Checks whether a non-constant segment passes through point p; returns parameter if found.
std::optional<Rational> parameter_at_point(const Segment &s, const Point &p, const Rational &tolerance) {
    const auto fx = subtract(from_bezier(coordinates(s, &Point::x)), {p.x});
    const auto fy = subtract(from_bezier(coordinates(s, &Point::y)), {p.y});
    const auto g = gcd(fx, fy);
    if (g.size() <= 1)
        return std::nullopt;
    const auto roots = roots01(g, tolerance);
    if (!roots.exact.empty())
        return roots.exact.front();
    if (!roots.enclosed.empty())
        return (roots.enclosed.front()[0] + roots.enclosed.front()[1]) / 2;
    return std::nullopt;
}

struct Meeting {
    Rational ta, tb;
    Point pa, pb; // equal when the meeting point is exact
};

// A common point of two segments, or two close points around one.
std::optional<Meeting> segments_meet(const Segment &a, const Segment &b, const Rational &tolerance) {
    if (is_constant_segment(a)) {
        if (!is_constant_segment(b)) {
            if (const auto t = parameter_at_point(b, a.front(), tolerance))
                return Meeting{0, *t, a.front(), evaluate(b, *t)};
        } else if (a.front() == b.front()) {
            return Meeting{0, 0, a.front(), b.front()};
        }
        return std::nullopt;
    }
    if (is_constant_segment(b)) {
        if (const auto t = parameter_at_point(a, b.front(), tolerance))
            return Meeting{*t, 0, evaluate(a, *t), b.front()};
        return std::nullopt;
    }
    const auto common = intersections(a, b, tolerance);
    if (common.points.empty())
        return common.coincident ? std::optional(Meeting{0, 0, a.front(), b.front()}) : std::nullopt;
    const auto &x = common.points.front();
    if (x.exact)
        return Meeting{x.ta_lower, x.tb_lower, x.lower, x.lower};
    const Rational ta = (x.ta_lower + x.ta_upper) / 2, tb = (x.tb_lower + x.tb_upper) / 2;
    return Meeting{ta, tb, evaluate(a, ta), evaluate(b, tb)};
}

// The part of a segment between two parameters.
struct Piece {
    std::size_t contour, segment;
    Rational lo, hi;
    Segment controls;

    bool line() const { return controls.size() == 2; }
    Place start() const { return {contour, segment, lo, controls.front()}; }
    Place end() const { return {contour, segment, hi, controls.back()}; }
    Place at(const Rational &t, const Point &point) const { return {contour, segment, t, point}; }

    // The nearest point of a line to a query.
    Place project(const Point &query) const {
        const auto near = closest_on_chord(query, controls[0], controls[1]);
        return at(lo + (hi - lo) * near.t, near.point);
    }
};

std::pair<Piece, Piece> halve(Piece piece) {
    const Rational middle = (piece.lo + piece.hi) / 2;
    auto [left, right] = halves(std::move(piece.controls));
    return {{piece.contour, piece.segment, piece.lo, middle, std::move(left)},
            {piece.contour, piece.segment, middle, piece.hi, std::move(right)}};
}

// The fewest bits, at least 64, for square roots within a quarter of a tolerance.
unsigned sqrt_precision(const Rational &tolerance) {
    unsigned bits = 64;
    while ((cpp_int(1) << bits) * numerator(tolerance) < 4 * denominator(tolerance))
        ++bits;
    return bits;
}

// Branch and bound over pairs of pieces. The best pair of points seen is an
// upper bound and the closest pair of control hulls left is a lower bound.
class CurveSearch {
  public:
    CurveSearch(const Outline &a, const Outline &b, const Rational &tolerance)
        : a_(whole_segments(a)), b_(whole_segments(b)), tolerance_(tolerance) {}

    std::optional<OutlineDistance> run() {
        if (a_.empty() || b_.empty())
            return std::nullopt;
        seed();
        if (!met()) {
            collect();
            refine();
        }
        return result();
    }

  private:
    struct Whole {
        Piece piece;
        Box box;
    };
    struct Pair {
        Rational lower; // squared distance of the control hulls
        Piece a, b;
        bool operator<(const Pair &other) const { return lower > other.lower; } // the nearest on top
    };

    std::vector<Whole> a_, b_;
    Rational tolerance_;
    std::optional<OutlineDistance> best_;
    std::vector<Pair> heap_;

    static std::vector<Whole> whole_segments(const Outline &outline) {
        std::vector<Whole> all;
        for (std::size_t c = 0; c < outline.contours.size(); ++c)
            for (std::size_t i = 0; i < outline.contours[c].size(); ++i) {
                const auto &s = outline.contours[c][i];
                require_segment(s);
                all.push_back({{c, i, 0, 1, s}, control_box(s)});
            }
        return all;
    }

    const Rational &upper() const { return best_->distance2_upper; }
    bool met() const { return upper() == 0; }

    void offer(const Place &a, const Place &b) {
        const auto candidate = between(a, b);
        if (!best_ || candidate.distance2_upper < upper())
            best_ = candidate;
    }

    // An upper bound from segment ends, projections onto lines and crossings of
    // lines. This settles pairs of lines.
    void seed() {
        for (const auto &[a, box_a] : a_)
            for (const auto &[b, box_b] : b_) {
                if (best_ && box_dist2(box_a, box_b) >= upper())
                    continue;
                offer(a.start(), b.start());
                offer(a.start(), b.end());
                offer(a.end(), b.start());
                offer(a.end(), b.end());
                if (a.line() && b.line())
                    if (const auto hit = line_line_intersection(a.controls, b.controls)) {
                        const auto p = evaluate(a.controls, hit->first);
                        best_ = between(a.at(hit->first, p), b.at(hit->second, p));
                        return;
                    }
                if (a.line()) {
                    offer(a.project(b.controls.front()), b.start());
                    offer(a.project(b.controls.back()), b.end());
                }
                if (b.line()) {
                    offer(a.start(), b.project(a.controls.front()));
                    offer(a.end(), b.project(a.controls.back()));
                }
                if (met())
                    return;
            }
    }

    // Queues every pair with a curve that may still beat the best distance.
    void collect() {
        const Rational meet_tolerance = std::min<Rational>(Rational(1, 1 << 20), tolerance_ / 128);
        for (const auto &[a, box_a] : a_)
            for (const auto &[b, box_b] : b_) {
                if ((a.line() && b.line()) || box_dist2(box_a, box_b) >= upper())
                    continue;
                const Rational lower = hull_pair_distance2(a.controls, b.controls);
                if (lower == 0)
                    if (const auto hit = segments_meet(a.controls, b.controls, meet_tolerance)) {
                        offer(a.at(hit->ta, hit->pa), b.at(hit->tb, hit->pb));
                        if (met())
                            return;
                    }
                if (lower < upper())
                    heap_.push_back({lower, a, b});
            }
        std::make_heap(heap_.begin(), heap_.end());
    }

    // sqrt(U) - sqrt(L) is within half the tolerance if U - L is within its
    // square or, for a positive L, within 2 sqrt(L) times it.
    bool narrow(const Rational &lower) const {
        const Rational half2 = tolerance_ * tolerance_ / 4, gap = upper() - lower;
        return gap <= half2 || (lower > 0 && gap * gap <= 4 * lower * half2);
    }

    void refine() {
        constexpr std::size_t max_steps = 100'000, max_pairs = 60'000;
        for (std::size_t steps = 0; !heap_.empty() && steps < max_steps && heap_.size() < max_pairs; ++steps) {
            if (narrow(std::min(upper(), heap_.front().lower)))
                return;
            std::pop_heap(heap_.begin(), heap_.end());
            auto pair = std::move(heap_.back());
            heap_.pop_back();
            split(std::move(pair.a), std::move(pair.b));
            if (met())
                return;
        }
    }

    // Halves the larger piece, or both when their sizes are close.
    void split(Piece a, Piece b) {
        const Rational size_a = control_diameter2(a.controls), size_b = control_diameter2(b.controls);
        const bool split_a = size_b <= 4 * size_a, split_b = size_a <= 4 * size_b;
        std::vector<Piece> parts_a, parts_b;
        const auto divide = [](bool halved, const Piece &piece, std::vector<Piece> &parts) {
            if (!halved) {
                parts.push_back(piece);
                return;
            }
            auto [left, right] = halve(piece);
            parts.push_back(std::move(left));
            parts.push_back(std::move(right));
        };
        divide(split_a, a, parts_a);
        divide(split_b, b, parts_b);
        const auto middle_a = parts_a.front().end(), middle_b = parts_b.front().end();
        if (split_a && split_b)
            offer(middle_a, middle_b);
        if (split_a) {
            offer(middle_a, b.start());
            offer(middle_a, b.end());
        }
        if (split_b) {
            offer(a.start(), middle_b);
            offer(a.end(), middle_b);
        }
        if (!split_b && b.line())
            offer(middle_a, b.project(middle_a.point));
        if (!split_a && a.line())
            offer(a.project(middle_b.point), middle_b);
        if (met())
            return;
        for (const auto &x : parts_a)
            for (const auto &y : parts_b)
                push(x, y);
    }

    void push(const Piece &a, const Piece &b) {
        if (box_dist2(control_box(a.controls), control_box(b.controls)) >= upper())
            return;
        const Rational lower = hull_pair_distance2(a.controls, b.controls);
        if (lower < upper()) {
            heap_.push_back({lower, a, b});
            std::push_heap(heap_.begin(), heap_.end());
        }
    }

    OutlineDistance result() const {
        auto r = *best_;
        if (met())
            return r;
        r.distance2_lower = heap_.empty() ? upper() : std::min(upper(), heap_.front().lower);
        const auto bits = sqrt_precision(tolerance_);
        r.lower = sqrt_bounds(r.distance2_lower, bits).first;
        r.upper = sqrt_bounds(r.distance2_upper, bits).second;
        return r;
    }
};

std::optional<OutlineDistance> find_meeting(const Outline &a, const Outline &b, const Rational &tolerance) {
    for (std::size_t ca = 0; ca < a.contours.size(); ++ca)
        for (std::size_t sa = 0; sa < a.contours[ca].size(); ++sa) {
            const auto &s = a.contours[ca][sa];
            const auto box = control_box(s);
            for (std::size_t cb = 0; cb < b.contours.size(); ++cb)
                for (std::size_t sb = 0; sb < b.contours[cb].size(); ++sb) {
                    const auto &q = b.contours[cb][sb];
                    if (!boxes_meet(box, control_box(q)))
                        continue;
                    if (const auto hit = segments_meet(s, q, tolerance))
                        return between({ca, sa, hit->ta, hit->pa}, {cb, sb, hit->tb, hit->pb});
                }
        }
    return std::nullopt;
}

} // namespace

std::optional<OutlineDistance> curve_distance(const Outline &a, const Outline &b, const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Curve distance tolerance must be positive");
    return CurveSearch(a, b, tolerance).run();
}

std::optional<OutlineDistance> fill_distance(const Outline &a, const Outline &b, const Rational &tolerance) {
    auto distance = curve_distance(a, b, tolerance);
    if (!distance)
        return std::nullopt;
    const auto overlapping = [](OutlineDistance at) {
        at.distance2_lower = at.distance2_upper = at.lower = at.upper = 0;
        at.overlapping = true;
        return at;
    };
    if (distance->distance2_upper == 0)
        return overlapping(*distance);
    if (distance->distance2_lower == 0)
        if (const auto place = find_meeting(a, b, tolerance))
            return overlapping(*place);

    // Boundaries that do not meet leave each contour wholly inside or outside.
    const auto any_inside = [](const Outline &inner, const Outline &outer) {
        return std::any_of(inner.contours.begin(), inner.contours.end(), [&](const Contour &c) {
            return !c.empty() && contains(outer, c.front().front()).value_or(true);
        });
    };
    if (any_inside(a, b) || any_inside(b, a))
        return overlapping(*distance);
    return distance;
}

} // namespace glyphometry
