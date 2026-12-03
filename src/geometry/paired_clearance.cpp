#include <glyphometry/paired_clearance.hpp>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {
using boost::multiprecision::cpp_int;
constexpr unsigned max_depth = 48;
constexpr std::size_t max_segments = 512;

bool fits(const Rational& value) {
    const cpp_int n = numerator(value);
    return (n == 0 || boost::multiprecision::msb(n < 0 ? -n : n) < 128) &&
           boost::multiprecision::msb(denominator(value)) < 128;
}

void validate(const Outline& outline) {
    if (outline.contours.size() > max_segments)
        throw std::invalid_argument("segment_limit");
    std::size_t count = 0;
    for (const auto& contour : outline.contours) {
        if (contour.empty())
            throw std::invalid_argument("empty_contour");
        if (contour.size() > max_segments - count)
            throw std::invalid_argument("segment_limit");
        count += contour.size();
        for (std::size_t i = 0; i < contour.size(); ++i) {
            const auto& s = contour[i];
            if (s.size() < 2 || s.size() > 4)
                throw std::invalid_argument("unsupported_degree");
            const auto& next = contour[(i + 1) % contour.size()];
            if (next.empty() || s.back() != next.front())
                throw std::invalid_argument("open_contour");
            for (const auto& p : s)
                if (!fits(p.x) || !fits(p.y))
                    throw std::invalid_argument("coordinate_limit");
        }
    }
}

struct Mark {
    Rational left, right, floor;
};

Mark rectangle(const Outline& outline) {
    if (outline.contours.size() != 1 || outline.contours.front().size() != 4)
        throw std::invalid_argument("expected_rectangle");
    const auto& contour = outline.contours.front();
    const auto& start = contour.front().front();
    Mark mark{start.x, start.x, start.y};
    Rational top = start.y;
    for (const auto& s : contour) {
        const auto& a = s.front();
        const auto& b = s.back();
        if (s.size() != 2 || ((a.x == b.x) == (a.y == b.y)))
            throw std::invalid_argument("expected_rectangle");
        mark.left = std::min(mark.left, a.x);
        mark.right = std::max(mark.right, a.x);
        mark.floor = std::min(mark.floor, a.y);
        top = std::max(top, a.y);
    }
    unsigned corners = 0;
    for (const auto& s : contour) {
        const Point& p = s.front();
        if ((p.x != mark.left && p.x != mark.right) || (p.y != mark.floor && p.y != top))
            throw std::invalid_argument("expected_rectangle");
        corners |= 1u << (2u * (p.x == mark.right) + (p.y == top));
    }
    if (corners != 15)
        throw std::invalid_argument("expected_rectangle");
    return mark;
}

// Power coefficients for one coordinate of a Bernstein segment.
struct Polynomial {
    std::array<Rational, 4> c{};
    unsigned degree;

    Polynomial(const Segment& s, Rational Point::*axis) : degree(static_cast<unsigned>(s.size() - 1)) {
        std::array<Rational, 4> p{};
        for (unsigned i = 0; i <= degree; ++i)
            p[i] = s[i].*axis;
        c[0] = p[0];
        c[1] = degree * (p[1] - p[0]);
        if (degree >= 2)
            c[2] = (degree == 2 ? 1 : 3) * (p[2] - 2 * p[1] + p[0]);
        if (degree == 3)
            c[3] = p[3] - 3 * p[2] + 3 * p[1] - p[0];
        while (degree && c[degree] == 0)
            --degree;
    }

    Rational operator()(const Rational& t) const {
        Rational value = c[degree];
        for (unsigned i = degree; i > 0; --i)
            value = value * t + c[i - 1];
        return value;
    }
};

// The target is known to occur on a strictly monotone coordinate.
GapInterval inverse(const Polynomial& p, const Rational& target, bool increasing, unsigned depth) {
    if (p.degree == 1) {
        const Rational t = (target - p.c[0]) / p.c[1];
        return {t, t};
    }
    GapInterval t{0, 1};
    if (p.c[0] == target) return {0, 0};
    if (p(1) == target) return {1, 1};
    for (unsigned i = 0; i < depth; ++i) {
        const Rational mid = (t.lower + t.upper) / 2;
        const Rational v = p(mid);
        if (v == target) return {mid, mid};
        if ((v < target) == increasing) t.lower = mid;
        else t.upper = mid;
    }
    return t;
}

struct Branch {
    Polynomial x, y;
    Rational edge, floor;
    bool rising;

    GapInterval height(const Rational& at, unsigned depth) const {
        const auto t = inverse(x, at, true, depth);
        if (rising) return {y(t.lower), y(t.upper)};
        return {y(t.upper), y(t.lower)};
    }
    GapInterval clearance(const Rational& shift, unsigned depth) const {
        const auto h = height(edge + shift, depth);
        return {floor - h.upper, floor - h.lower};
    }
};

bool isolated(const Outline& body, const Segment& candidate, const GapInterval& slab, const Rational& min_y) {
    for (const auto& contour : body.contours) {
        for (const auto& s : contour) {
            if (&s == &candidate) continue;
            if (std::all_of(s.begin(), s.end(), [&](const Point& p) { return p.x < slab.lower; }) ||
                std::all_of(s.begin(), s.end(), [&](const Point& p) { return p.x > slab.upper; }) ||
                std::all_of(s.begin(), s.end(), [&](const Point& p) { return p.y < min_y; }))
                continue;
            return false;
        }
    }
    return true;
}

Branch upper_cap(const Outline& body, const Mark& mark, const GapInterval& shifts, bool rising, unsigned depth) {
    const GapInterval slab{mark.left + shifts.lower, mark.right + shifts.upper};
    for (const auto& contour : body.contours) {
        for (const auto& segment : contour) {
            Segment s = segment;
            if (s.front().x > s.back().x)
                std::reverse(s.begin(), s.end());
            if (s.front().x >= slab.lower || s.back().x <= slab.upper || s.front().y == s.back().y)
                continue;
            bool monotone = true;
            for (std::size_t i = 1; i < s.size(); ++i) {
                if (s[i].x < s[i - 1].x || (rising ? s[i].y < s[i - 1].y : s[i].y > s[i - 1].y))
                    monotone = false;
            }
            if (!monotone) continue;
            Branch cap{Polynomial(s, &Point::x), Polynomial(s, &Point::y),
                       rising ? mark.right : mark.left, mark.floor, rising};
            const auto h = cap.height(rising ? slab.lower : slab.upper, depth);
            // Above a unique transverse top arc the winding is zero. Crossing
            // the arc changes it by one, so this arc bounds the nonzero fill.
            if (isolated(body, segment, slab, h.lower))
                return cap;
        }
    }
    throw std::invalid_argument(rising ? "unsupported_left_cap" : "unsupported_right_cap");
}

std::optional<GapInterval> clipped(Rational lo, Rational hi) {
    if (lo > hi) return std::nullopt;
    return GapInterval{std::move(lo), std::move(hi)};
}

using Cover = std::optional<GapInterval>;
Cover intersect(const Cover& a, const Cover& b) {
    if (!a || !b) return std::nullopt;
    return clipped(std::max(a->lower, b->lower), std::min(a->upper, b->upper));
}

struct Feasibility {
    Cover inner, outer;
};

// Invert the level in y once, then project the parameter bracket onto x.
// The threshold uses a closed inequality, including equality at an endpoint.
Feasibility feasible(const Branch& b, const PairedClearanceQuery& q) {
    const Rational level = b.floor - q.threshold;
    const Rational first = b.y(0), last = b.y(1);
    if (level >= std::max(first, last)) return {q.shifts, q.shifts};
    if (level < std::min(first, last)) return {};
    const auto t = inverse(b.y, level, b.rising, q.depth);
    const Rational lo = b.x(t.lower) - b.edge, hi = b.x(t.upper) - b.edge;
    if (b.rising)
        return {clipped(q.shifts.lower, std::min(q.shifts.upper, lo)),
                clipped(q.shifts.lower, std::min(q.shifts.upper, hi))};
    return {clipped(std::max(q.shifts.lower, hi), q.shifts.upper),
            clipped(std::max(q.shifts.lower, lo), q.shifts.upper)};
}

enum class Order { left_smaller, equal, right_smaller, uncertain };

Order order_at(const Branch& left, const Branch& right, const Rational& d, unsigned depth) {
    const auto a = left.clearance(d, depth), b = right.clearance(d, depth);
    if (a.upper <= b.lower) {
        if (a.lower == b.upper) return Order::equal;
        return Order::left_smaller;
    }
    if (b.upper <= a.lower) return Order::right_smaller;
    return Order::uncertain;
}

GapInterval peak(const Branch& left, const Branch& right, const PairedClearanceQuery& q, unsigned depth) {
    GapInterval r = q.shifts;
    auto order = [&](const Rational& d) { return order_at(left, right, d, depth); };
    const auto a = order(r.lower), b = order(r.upper);
    if (a == Order::left_smaller || a == Order::equal) return {r.lower, r.lower};
    if (b == Order::right_smaller || b == Order::equal) return {r.upper, r.upper};
    for (unsigned i = 0; i < q.depth; ++i) {
        const Rational mid = (r.lower + r.upper) / 2;
        switch (order(mid)) {
        case Order::equal: return {mid, mid};
        case Order::right_smaller: r.lower = mid; break;
        case Order::left_smaller: r.upper = mid; break;
        case Order::uncertain: {
            // A true crossing at the midpoint need never acquire a strict
            // sign. Try both sides before accepting a wider enclosure.
            const Rational below = (r.lower + mid) / 2, above = (r.upper + mid) / 2;
            const auto s = order(below), t = order(above);
            if (s == Order::equal) return {below, below};
            if (t == Order::equal) return {above, above};
            if (s == Order::left_smaller) r.upper = below;
            else if (t == Order::right_smaller) r.lower = above;
            else {
                if (s == Order::right_smaller) r.lower = below;
                if (t == Order::left_smaller) r.upper = above;
                if (s == Order::uncertain && t == Order::uncertain) return r;
            }
            break;
        }
        }
    }
    return r;
}
} // namespace

PairedClearanceResult paired_clearance(const Outline& body, const Outline& left, const Outline& right,
                                       const PairedClearanceQuery& q) {
    try {
        if (body.frame.empty() || body.frame != left.frame || body.frame != right.frame ||
            !body.units_per_em || body.units_per_em != left.units_per_em || body.units_per_em != right.units_per_em)
            throw std::invalid_argument("incompatible_frame");
        if (!fits(q.shifts.lower) || !fits(q.shifts.upper) || !fits(q.threshold))
            throw std::invalid_argument("coordinate_limit");
        if (q.shifts.lower > q.shifts.upper || q.depth == 0 || q.depth > max_depth)
            throw std::invalid_argument("invalid_query");
        validate(body);
        validate(left);
        validate(right);
        const auto lm = rectangle(left), rm = rectangle(right);
        if (lm.right >= rm.left) throw std::invalid_argument("unordered_marks");
        // Inner x inversions get guard bits so that the outer shift bisection
        // can usually separate near crossings. Every decision still uses bounds.
        const unsigned depth = q.depth + 16;
        const auto l = upper_cap(body, lm, q.shifts, true, depth);
        const auto r = upper_cap(body, rm, q.shifts, false, depth);
        const auto dx = peak(l, r, q, depth);
        const Rational mid = (dx.lower + dx.upper) / 2;
        const auto ml = l.clearance(mid, depth), mr = r.clearance(mid, depth);
        const auto ll = l.clearance(dx.lower, depth), rr = r.clearance(dx.upper, depth);
        const auto fl = feasible(l, q), fr = feasible(r, q);
        const GapInterval best{std::min(ml.lower, mr.lower), std::min(ll.upper, rr.upper)};
        auto inner = intersect(fl.inner, fr.inner), outer = intersect(fl.outer, fr.outer);
        if (best.upper < q.threshold) outer.reset();
        if (best.lower >= q.threshold) {
            // The midpoint witnesses this lower bound. Superlevel sets of a
            // decreasing and an increasing branch intersect in an interval.
            if (inner) {
                inner->lower = std::min(inner->lower, mid);
                inner->upper = std::max(inner->upper, mid);
            } else {
                inner = GapInterval{mid, mid};
            }
        }
        return {PairedClearanceProof{dx, best, std::move(inner), std::move(outer)}, "bounded"};
    } catch (const std::invalid_argument& e) {
        return {std::nullopt, e.what()};
    }
}
} // namespace glyphometry
