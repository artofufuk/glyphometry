// Along a linear master path the area and tangent determinants are at
// most quadratic. The cubic double-point tests use quartic predicates.

#include <glyphometry/glyph_math.hpp>
#include "area_integral.hpp"
#include "polynomial.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {

using detail::Polynomial;
using VecPoly = std::array<Polynomial, 2>;

int sign_of(const Rational &v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

Roots to_roots(const detail::RootSet &s) { return Roots{s.exact, s.enclosed}; }

// Monic square-free part of p.
Polynomial square_free(Polynomial p) {
    detail::trim(p);
    if (p.size() <= 1)
        return p;
    const auto g = detail::gcd(p, detail::derivative(p));
    auto f = detail::divide_polynomials(std::move(p), g).first;
    if (!detail::is_zero(f) && f.back() != 0) {
        const Rational lead = f.back();
        for (auto &c : f)
            c /= lead;
    }
    return f;
}

// Accumulate distinct non-constant square-free factors into acc.
void add_distinct_factor(Polynomial &acc, Polynomial f) {
    detail::trim(f);
    if (detail::is_zero(f) || f.size() <= 1)
        return;
    f = square_free(std::move(f));
    if (detail::is_zero(acc)) {
        acc = std::move(f);
        return;
    }
    const auto g = detail::gcd(acc, f);
    f = detail::divide_polynomials(std::move(f), g).first;
    if (f.size() > 1) {
        const Rational lead = f.back();
        for (auto &c : f)
            c /= lead;
        acc = detail::multiply(acc, f);
    }
}

struct Event {
    Rational lo, hi;
    bool exact = false;
};

// Isolate all roots of square-free M_sf in (0, 1) as sorted, strictly disjoint
// events inside (0, 1).
std::vector<Event> isolate_separated_events(Polynomial M_sf, const Rational &tolerance) {
    detail::trim(M_sf);
    if (M_sf.size() <= 1)
        return {};
    for (const Rational &end : {Rational(0), Rational(1)}) {
        if (detail::evaluate(M_sf, end) == 0)
            M_sf = detail::divide_polynomials(std::move(M_sf), Polynomial{-end, 1}).first;
    }
    if (M_sf.size() <= 1)
        return {};
    const auto rs = detail::roots01(M_sf, tolerance);
    // Divide out exact roots so no enclosed interval starts or ends on a root of M_sf.
    for (const auto &t : rs.exact) {
        if (detail::evaluate(M_sf, t) == 0)
            M_sf = detail::divide_polynomials(std::move(M_sf), Polynomial{-t, 1}).first;
    }
    std::vector<Event> events;
    events.reserve(rs.exact.size() + rs.enclosed.size());
    for (const auto &t : rs.exact) {
        if (t > 0 && t < 1)
            events.push_back({t, t, true});
    }
    for (const auto &iv : rs.enclosed)
        events.push_back({iv[0], iv[1], false});
    std::sort(events.begin(), events.end(), [](const Event &a, const Event &b) {
        return a.lo != b.lo ? a.lo < b.lo : a.hi < b.hi;
    });

    const auto bisect_event = [&](Event &e) {
        if (e.exact)
            return;
        const Rational mid = (e.lo + e.hi) / 2;
        const int sm = sign_of(detail::evaluate(M_sf, mid));
        if (sm == 0) {
            e = {mid, mid, true};
            return;
        }
        const int sl = sign_of(detail::evaluate(M_sf, e.lo));
        (sm == sl ? e.lo : e.hi) = mid;
    };

    for (auto &e : events) {
        while (!e.exact && (e.lo <= 0 || e.hi >= 1))
            bisect_event(e);
    }
    for (std::size_t m = 0; m + 1 < events.size(); ++m) {
        while (events[m].hi >= events[m + 1].lo) {
            bisect_event(events[m]);
            bisect_event(events[m + 1]);
        }
    }
    return events;
}

void sort_roots(Roots &r) {
    std::sort(r.exact.begin(), r.exact.end());
    r.exact.erase(std::unique(r.exact.begin(), r.exact.end()), r.exact.end());
    std::sort(r.enclosed.begin(), r.enclosed.end());
}

// Expand the bilinear cross product along a single interpolation axis.
// The positive scale factor does not change the roots.
Polynomial area_polynomial(const Contour &a, const Contour &b) {
    Rational left = 0, mixed = 0, right = 0;
    detail::for_area_pairs(a, [&](std::size_t s, std::size_t i, std::size_t j, unsigned w) {
        left += w * detail::area_cross(a[s][i], a[s][j]);
        mixed += w * (detail::area_cross(a[s][i], b[s][j]) + detail::area_cross(b[s][i], a[s][j]));
        right += w * detail::area_cross(b[s][i], b[s][j]);
    });
    Polynomial p{left, mixed - 2 * left, left - mixed + right};
    detail::trim(p);
    return p;
}

Point diff(const Point &p, const Point &q) { return {q.x - p.x, q.y - p.y}; }

Rational dot(const Point &a, const Point &b) { return a.x * b.x + a.y * b.y; }

// A linear vector has an isolated interior zero exactly when its two
// endpoint values are nonzero and antiparallel.
std::optional<Rational> collapse_time(const Point &a, const Point &b) {
    if (detail::area_cross(a, b) != 0 || dot(a, b) >= 0)
        return std::nullopt;
    return a.x != 0 ? Rational(a.x / (a.x - b.x)) : Rational(a.y / (a.y - b.y));
}

void append_join_hazard(const Point &in0, const Point &out0, const Point &in1, const Point &out1,
                        std::size_t contour, std::size_t node, std::vector<Hazard> &out) {
    const auto smooth = [](const Point &u, const Point &v) {
        return detail::area_cross(u, v) == 0 && dot(u, v) > 0;
    };
    if (!smooth(in0, out0) || !smooth(in1, out1))
        return;

    // The endpoint determinants vanish, leaving only t(1-t) times the
    // mixed term. A nonzero mixed term rules out opposition everywhere.
    if (detail::area_cross(in0, out1) + detail::area_cross(in1, out0) != 0) {
        out.push_back({HazardKind::smoothness_lost, contour, node, {}});
        return;
    }

    // Collinear tangents oppose each other only between distinct zeros.
    // If both retract at once their directions still agree on either side.
    const auto in_time = collapse_time(in0, in1);
    if (!in_time)
        return;
    const auto out_time = collapse_time(out0, out1);
    if (out_time && *in_time != *out_time) {
        const auto [lo, hi] = std::minmax(*in_time, *out_time);
        out.push_back({HazardKind::cusp, contour, node, Roots{{lo, hi}, {}}});
    }
}

// Linear vector u0 + t (u1 - u0) as two polynomials.
VecPoly linear(const Point &u0, const Point &u1) {
    return {Polynomial{u0.x, u1.x - u0.x}, Polynomial{u0.y, u1.y - u0.y}};
}

Polynomial vec_cross(const VecPoly &u, const VecPoly &v) {
    auto c = detail::subtract(detail::multiply(u[0], v[1]), detail::multiply(u[1], v[0]));
    detail::trim(c);
    return c;
}

// Inside an event bracket exactly one distinct root of the product
// occurs. A single factor of degree at most four suffices to represent
// that root for sign queries, even when it has multiplicity > 1.
using Factors = std::array<const Polynomial *, 4>;

Polynomial event_factor(const Event &e, const Factors &factors) {
    for (const auto *f : factors) {
        if (f->size() <= 1)
            continue;
        auto m = detail::restrict_polynomial(*f, e.lo, e.hi);
        if (detail::cauchy_index(detail::derivative(m), m) == 1)
            return m;
    }
    throw std::logic_error("Cubic event bracket contains no isolated root");
}

void append_cubic_hazards(const Segment &sa, const Segment &sb, std::size_t contour, std::size_t segment,
                          const Rational &tolerance, std::vector<Hazard> &out) {
    const auto power = [](const Segment &s) {
        const Point a{s[3].x - 3 * s[2].x + 3 * s[1].x - s[0].x,
                      s[3].y - 3 * s[2].y + 3 * s[1].y - s[0].y};
        const Point b{3 * (s[2].x - 2 * s[1].x + s[0].x),
                      3 * (s[2].y - 2 * s[1].y + s[0].y)};
        const Point c{3 * (s[1].x - s[0].x),
                      3 * (s[1].y - s[0].y)};
        return std::array<Point, 3>{a, b, c};
    };

    const auto p0 = power(sa), p1 = power(sb);
    const auto a = linear(p0[0], p1[0]);
    const auto b = linear(p0[1], p1[1]);
    const auto c = linear(p0[2], p1[2]);

    const auto p = vec_cross(a, b);
    if (detail::is_zero(p))
        return; // No isolated double point when the leading vectors are parallel.
    const auto q = vec_cross(c, a); // -(a x c)
    const auto r = vec_cross(b, c);

    // Discriminant numerator D = 4 p r - 3 q^2, and boundary polynomials E0, E1.
    const auto D = detail::subtract(detail::multiply({4}, detail::multiply(p, r)),
                                    detail::multiply({3}, detail::multiply(q, q)));
    const auto E0 = detail::subtract(detail::multiply(q, q), detail::multiply(p, r));
    const auto E1 = detail::add(detail::subtract(detail::multiply(p, p), detail::multiply(p, q)), E0);
    const auto two_p_minus_q = detail::subtract(detail::multiply({2}, p), q);

    // For the two curve parameters s and u, the sum is q/p and the
    // discriminant is D/p^2. E0/p^2 = su and E1/p^2 = (1-s)(1-u).
    // Each product and its corresponding sum must be nonnegative.
    using Kind = SelfIntersection::Kind;
    const auto classify = [&](const auto &sign) {
        const int orientation = sign(p);
        if (!orientation)
            return Kind::none;
        const int discriminant = sign(D);
        if (discriminant < 0 || sign(E0) < 0 || sign(E1) < 0 ||
            orientation * sign(q) < 0 || orientation * sign(two_p_minus_q) < 0)
            return Kind::none;
        return discriminant == 0 ? Kind::cusp : Kind::loop;
    };
    const auto kind_at = [&](const Rational &t) {
        return classify([&](const Polynomial &f) { return sign_of(detail::evaluate(f, t)); });
    };

    // q^2 = D + 4 E0 and (2p-q)^2 = D + 4 E1. Neither sum can
    // change sign in an admissible cell without a root of these factors.
    const Factors factors{&p, &D, &E0, &E1};
    Polynomial events_poly{0};
    for (const auto *f : factors)
        add_distinct_factor(events_poly, *f);
    const auto events = isolate_separated_events(std::move(events_poly), tolerance);
    const auto event_kind = [&](const Event &e) {
        if (e.exact)
            return kind_at(e.lo);
        // Sturm-Tarski: the index of m' f / m gives the sign of f at
        // the unique root in (0,1), including zero at a shared root.
        const auto m = event_factor(e, factors);
        const auto slope = detail::derivative(m);
        return classify([&](const Polynomial &f) {
            if (f.size() == 1)
                return sign_of(f.front());
            return detail::cauchy_index(detail::multiply(slope, detail::restrict_polynomial(f, e.lo, e.hi)), m);
        });
    };

    // Test the event itself as well as both neighboring open cells.
    // A loop can touch a parameter endpoint for just one axis value.
    std::vector<Kind> cells, points;
    cells.reserve(events.size() + 1);
    points.reserve(events.size());
    Rational prev = 0;
    for (const auto &e : events) {
        cells.push_back(kind_at((prev + e.lo) / 2));
        points.push_back(event_kind(e));
        prev = e.hi;
    }
    cells.push_back(kind_at((prev + 1) / 2));

    const auto record = [&](Kind target, HazardKind hazard) {
        Roots transitions;
        for (std::size_t i = 0; i < events.size(); ++i) {
            const bool before = cells[i] == target;
            if (before == (cells[i + 1] == target) && before == (points[i] == target))
                continue;
            const auto &e = events[i];
            if (e.exact)
                transitions.exact.push_back(e.lo);
            else
                transitions.enclosed.push_back({e.lo, e.hi});
        }
        if (cells.front() == target || !transitions.exact.empty() || !transitions.enclosed.empty())
            out.push_back({hazard, contour, segment, std::move(transitions)});
    };
    record(Kind::cusp, HazardKind::cubic_cusp);
    record(Kind::loop, HazardKind::cubic_loop);
}

bool interior(const Roots &r) {
    const auto inside = [](const Rational &t) { return t > 0 && t < 1; };
    return std::any_of(r.exact.begin(), r.exact.end(), inside) || !r.enclosed.empty();
}

Roots only_interior(Roots r) {
    std::erase_if(r.exact, [](const Rational &t) { return t <= 0 || t >= 1; });
    return r;
}

} // namespace

const char *name(HazardKind kind) {
    switch (kind) {
    case HazardKind::area_zero: return "area_zero";
    case HazardKind::control_collapse: return "control_collapse";
    case HazardKind::smoothness_lost: return "smoothness_lost";
    case HazardKind::cusp: return "cusp";
    case HazardKind::cubic_cusp: return "cubic_cusp";
    case HazardKind::cubic_loop: return "cubic_loop";
    }
    return "unknown";
}

std::optional<std::vector<Hazard>> interpolation_hazards(const Outline &a, const Outline &b,
                                                         const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Expected a positive tolerance");
    if (!compatibility(a, b).compatible)
        return std::nullopt;
    std::vector<Hazard> out;
    for (std::size_t i = 0; i < a.contours.size(); ++i) {
        const auto &ca = a.contours[i], &cb = b.contours[i];
        if (ca.empty())
            continue;

        const auto area = area_polynomial(ca, cb);
        if (detail::is_zero(area)) {
            out.push_back({HazardKind::area_zero, i, 0, {}});
        } else {
            auto r = only_interior(to_roots(detail::roots01(area, tolerance)));
            if (interior(r))
                out.push_back({HazardKind::area_zero, i, 0, std::move(r)});
        }

        for (std::size_t j = 0; j < ca.size(); ++j) {
            Roots collapses;
            for (std::size_t k = 0; k + 1 < ca[j].size(); ++k) {
                const Point u0 = diff(ca[j][k], ca[j][k + 1]), u1 = diff(cb[j][k], cb[j][k + 1]);
                if (auto t = collapse_time(u0, u1))
                    collapses.exact.push_back(std::move(*t));
            }
            if (!collapses.exact.empty()) {
                sort_roots(collapses);
                out.push_back({HazardKind::control_collapse, i, j, std::move(collapses)});
            }

            if (ca[j].size() == 4 && cb[j].size() == 4)
                append_cubic_hazards(ca[j], cb[j], i, j, tolerance, out);

            // The node between segment j and segment j + 1.
            const auto &na = ca[j], &nb = cb[j];
            const std::size_t node = (j + 1) % ca.size();
            const auto &ma = ca[node], &mb = cb[node];
            const Point in0 = diff(na[na.size() - 2], na.back()), in1 = diff(nb[nb.size() - 2], nb.back());
            const Point out0 = diff(ma[0], ma[1]), out1 = diff(mb[0], mb[1]);
            append_join_hazard(in0, out0, in1, out1, i, node, out);
        }
    }
    return out;
}

} // namespace glyphometry
