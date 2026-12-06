// Exact analysis of the whole interpolation path between two masters. Every
// quantity checked here is a polynomial of degree at most four in t, so each
// statement holds for every t in [0,1], not just for sampled instances.

#include <glyphometry/glyph_math.hpp>
#include <glyphometry/measure.hpp>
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

// Quotient and remainder of a / b, b nonzero after trimming.
std::pair<Polynomial, Polynomial> divide_poly(Polynomial a, Polynomial b) {
    detail::trim(a);
    detail::trim(b);
    Polynomial q(a.size() >= b.size() ? a.size() - b.size() + 1 : 1, 0);
    while (a.size() >= b.size() && !detail::is_zero(a)) {
        const std::size_t shift = a.size() - b.size();
        const Rational f = a.back() / b.back();
        q[shift] = f;
        for (std::size_t i = 0; i < b.size(); ++i)
            a[shift + i] -= f * b[i];
        a.pop_back();
        detail::trim(a);
        if (a.size() < b.size())
            break;
    }
    detail::trim(q);
    return {q, a};
}

// Monic square-free part of p.
Polynomial square_free(Polynomial p) {
    detail::trim(p);
    if (p.size() <= 1)
        return p;
    const auto g = detail::gcd(p, detail::derivative(p));
    auto f = divide_poly(std::move(p), g).first;
    if (!detail::is_zero(f) && f.back() != 0) {
        const Rational lead = f.back();
        for (auto &c : f)
            c /= lead;
    }
    return f;
}

// Coefficients of p(lo + (hi - lo) s) in s.
Polynomial restricted(const Polynomial &p, const Rational &lo, const Rational &hi) {
    Polynomial q{p.back()};
    for (std::size_t k = p.size() - 1; k-- > 0;) {
        Polynomial next(q.size() + 1, 0);
        for (std::size_t i = 0; i < q.size(); ++i) {
            next[i] += q[i] * lo;
            next[i + 1] += q[i] * (hi - lo);
        }
        next[0] += p[k];
        q = std::move(next);
    }
    return q;
}

// Returns +1 if every Bernstein coefficient on [lo, hi] is > 0, -1 if < 0, else 0.
int constant_sign_on(const Polynomial &poly, const Rational &lo, const Rational &hi) {
    const auto b = detail::bernstein(restricted(poly, lo, hi));
    bool all_pos = true, all_neg = true;
    for (const auto &c : b) {
        if (c <= 0)
            all_pos = false;
        if (c >= 0)
            all_neg = false;
    }
    return all_pos ? 1 : all_neg ? -1 : 0;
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
    f = divide_poly(std::move(f), g).first;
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
            M_sf = divide_poly(std::move(M_sf), Polynomial{-end, 1}).first;
    }
    if (M_sf.size() <= 1)
        return {};
    const auto rs = detail::roots01(M_sf, tolerance);
    // Divide out exact roots so no enclosed interval starts or ends on a root of M_sf.
    for (const auto &t : rs.exact) {
        if (detail::evaluate(M_sf, t) == 0)
            M_sf = divide_poly(std::move(M_sf), Polynomial{-t, 1}).first;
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

Rational contour_area(const Contour &c) {
    Outline o;
    o.contours = {c};
    return winding_moments(o).area;
}

// The quadratic through (0, v0), (1/2, vm), (1, v1).
Polynomial quadratic_through(const Rational &v0, const Rational &vm, const Rational &v1) {
    const Rational c2 = 2 * (v0 - 2 * vm + v1);
    Polynomial p{v0, v1 - v0 - c2, c2};
    detail::trim(p);
    return p;
}

Contour mix(const Contour &a, const Contour &b, const Rational &t) {
    Contour r = a;
    for (std::size_t j = 0; j < r.size(); ++j)
        for (std::size_t k = 0; k < r[j].size(); ++k) {
            const auto &p = a[j][k], &q = b[j][k];
            r[j][k] = {p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
        }
    return r;
}

Point diff(const Point &p, const Point &q) { return {q.x - p.x, q.y - p.y}; }

// Linear vector u0 + t (u1 - u0) as two polynomials.
VecPoly linear(const Point &u0, const Point &u1) {
    return {Polynomial{u0.x, u1.x - u0.x}, Polynomial{u0.y, u1.y - u0.y}};
}

Polynomial vec_cross(const VecPoly &u, const VecPoly &v) {
    auto c = detail::subtract(detail::multiply(u[0], v[1]), detail::multiply(u[1], v[0]));
    detail::trim(c);
    return c;
}

void append_cubic_hazards(const Segment &sa, const Segment &sb, std::size_t contour, std::size_t segment,
                          const Rational &tolerance, std::vector<Hazard> &out) {
    const auto mix_seg = [&](const Rational &t) {
        Segment s = sa;
        for (std::size_t k = 0; k < 4; ++k)
            s[k] = {sa[k].x + (sb[k].x - sa[k].x) * t, sa[k].y + (sb[k].y - sa[k].y) * t};
        return s;
    };
    const auto kind_at = [&](const Rational &t) {
        return self_intersection(mix_seg(t), Rational(1)).kind;
    };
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
        return; // quadratic/collinear throughout
    const auto q = vec_cross(c, a); // -(a x c)
    const auto r = vec_cross(b, c);

    // Discriminant numerator D = 4 p r - 3 q^2, and boundary polynomials E0, E1.
    const auto D = detail::subtract(detail::multiply({4}, detail::multiply(p, r)),
                                    detail::multiply({3}, detail::multiply(q, q)));
    const auto E0 = detail::subtract(detail::multiply(q, q), detail::multiply(p, r));
    const auto E1 = detail::add(detail::subtract(detail::multiply(p, p), detail::multiply(p, q)), E0);
    const auto two_p_minus_q = detail::subtract(detail::multiply({2}, p), q);

    // 1. Interior cusps (D(t) = 0, p(t) != 0, s(t) = q/(2p) in [0, 1]).
    if (detail::is_zero(D)) {
        Polynomial M_cusp{0};
        add_distinct_factor(M_cusp, p);
        add_distinct_factor(M_cusp, q);
        add_distinct_factor(M_cusp, two_p_minus_q);
        const auto events = isolate_separated_events(std::move(M_cusp), tolerance);
        bool has_cusp = false;
        Rational prev = 0;
        for (const auto &ev : events) {
            if (kind_at((prev + ev.lo) / 2) == SelfIntersection::Kind::cusp) {
                has_cusp = true;
                break;
            }
            prev = ev.hi;
        }
        if (!has_cusp && kind_at((prev + 1) / 2) == SelfIntersection::Kind::cusp)
            has_cusp = true;
        if (has_cusp)
            out.push_back({HazardKind::cubic_cusp, contour, segment, {}});
    } else {
        Roots cusp_roots;
        Polynomial F = square_free(D);
        F = divide_poly(std::move(F), detail::gcd(F, p)).first;
        const auto g0 = detail::gcd(F, q);
        F = divide_poly(std::move(F), g0).first;
        const auto g1 = detail::gcd(F, two_p_minus_q);
        F = divide_poly(std::move(F), g1).first;

        for (const auto &g : {g0, g1}) {
            if (g.size() <= 1)
                continue;
            const auto rg = detail::roots01(g, tolerance);
            for (const auto &t : rg.exact) {
                if (t > 0 && t < 1 && kind_at(t) == SelfIntersection::Kind::cusp)
                    cusp_roots.exact.push_back(t);
            }
        }
        if (F.size() > 1) {
            const auto rf = detail::roots01(F, tolerance);
            Polynomial F_bisect = F;
            for (const Rational &end : {Rational(0), Rational(1)}) {
                if (detail::evaluate(F_bisect, end) == 0)
                    F_bisect = divide_poly(std::move(F_bisect), Polynomial{-end, 1}).first;
            }
            for (const auto &t : rf.exact) {
                if (detail::evaluate(F_bisect, t) == 0)
                    F_bisect = divide_poly(std::move(F_bisect), Polynomial{-t, 1}).first;
                if (t > 0 && t < 1 && kind_at(t) == SelfIntersection::Kind::cusp)
                    cusp_roots.exact.push_back(t);
            }
            for (const auto &iv : rf.enclosed) {
                Rational a_lo = iv[0], a_hi = iv[1];
                while (true) {
                    if (a_lo > 0 && a_hi < 1) {
                        const int sp = constant_sign_on(p, a_lo, a_hi);
                        const int sq = constant_sign_on(q, a_lo, a_hi);
                        const int sw = constant_sign_on(two_p_minus_q, a_lo, a_hi);
                        if (sp != 0 && sq != 0 && sw != 0) {
                            if (sp == sq && sp == sw)
                                cusp_roots.enclosed.push_back({a_lo, a_hi});
                            break;
                        }
                    }
                    const Rational mid = (a_lo + a_hi) / 2;
                    const int sm = sign_of(detail::evaluate(F_bisect, mid));
                    if (sm == 0) {
                        if (mid > 0 && mid < 1 && kind_at(mid) == SelfIntersection::Kind::cusp)
                            cusp_roots.exact.push_back(mid);
                        break;
                    }
                    const int sl = sign_of(detail::evaluate(F_bisect, a_lo));
                    (sm == sl ? a_lo : a_hi) = mid;
                }
            }
        }
        if (!cusp_roots.exact.empty() || !cusp_roots.enclosed.empty()) {
            sort_roots(cusp_roots);
            out.push_back({HazardKind::cubic_cusp, contour, segment, std::move(cusp_roots)});
        }
    }

    // 2. Interior self-intersection loops across open cells between {p, D, E0, E1} roots.
    Polynomial M_sf{0};
    add_distinct_factor(M_sf, p);
    add_distinct_factor(M_sf, D);
    add_distinct_factor(M_sf, E0);
    add_distinct_factor(M_sf, E1);
    const auto events = isolate_separated_events(std::move(M_sf), tolerance);

    std::vector<bool> has_loop;
    has_loop.reserve(events.size() + 1);
    Rational prev = 0;
    for (const auto &ev : events) {
        has_loop.push_back(kind_at((prev + ev.lo) / 2) == SelfIntersection::Kind::loop);
        prev = ev.hi;
    }
    has_loop.push_back(kind_at((prev + 1) / 2) == SelfIntersection::Kind::loop);

    Roots transitions;
    for (std::size_t m = 0; m < events.size(); ++m) {
        if (events[m].exact) {
            const bool loop_at_exact = (kind_at(events[m].lo) == SelfIntersection::Kind::loop);
            if (has_loop[m] != has_loop[m + 1] || (!has_loop[m] && !has_loop[m + 1] && loop_at_exact))
                transitions.exact.push_back(events[m].lo);
        } else if (has_loop[m] != has_loop[m + 1]) {
            transitions.enclosed.push_back({events[m].lo, events[m].hi});
        }
    }

    const bool any_cell = std::any_of(has_loop.begin(), has_loop.end(), [](bool v) { return v; });
    if (any_cell || !transitions.exact.empty() || !transitions.enclosed.empty()) {
        sort_roots(transitions);
        out.push_back({HazardKind::cubic_loop, contour, segment, std::move(transitions)});
    }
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

        // The signed area is a quadratic form in the controls, so along the
        // path it is a quadratic in t, fixed by three exact samples.
        const Rational a0 = contour_area(ca), a1 = contour_area(cb);
        const auto area = quadratic_through(a0, contour_area(mix(ca, cb, Rational(1, 2))), a1);
        if (detail::is_zero(area)) {
            out.push_back({HazardKind::area_zero, i, 0, {}});
        } else {
            auto r = only_interior(to_roots(detail::roots01(area, tolerance)));
            if (interior(r))
                out.push_back({HazardKind::area_zero, i, 0, std::move(r)});
        }

        for (std::size_t j = 0; j < ca.size(); ++j) {
            // A control difference u(t) is linear; it vanishes inside (0,1)
            // exactly when the master vectors point in opposite directions.
            for (std::size_t k = 0; k + 1 < ca[j].size(); ++k) {
                const Point u0 = diff(ca[j][k], ca[j][k + 1]), u1 = diff(cb[j][k], cb[j][k + 1]);
                if (u0.x * u1.y - u0.y * u1.x != 0 || u0.x * u1.x + u0.y * u1.y >= 0)
                    continue;
                if (u0 == Point{} || u1 == Point{})
                    continue;
                const Point d = diff(u0, u1);
                const Rational t = d.x != 0 ? -u0.x / d.x : -u0.y / d.y;
                out.push_back({HazardKind::control_collapse, i, j, Roots{{t}, {}}});
                break;
            }

            if (ca[j].size() == 4 && cb[j].size() == 4)
                append_cubic_hazards(ca[j], cb[j], i, j, tolerance, out);

            // The node between segment j and segment j + 1.
            const auto &na = ca[j], &nb = cb[j];
            const auto &ma = ca[(j + 1) % ca.size()], &mb = cb[(j + 1) % cb.size()];
            const Point in0 = diff(na[na.size() - 2], na.back()), in1 = diff(nb[nb.size() - 2], nb.back());
            const Point out0 = diff(ma[0], ma[1]), out1 = diff(mb[0], mb[1]);
            const auto smooth = [](const Point &u, const Point &v) {
                return u != Point{} && v != Point{} && u.x * v.y - u.y * v.x == 0 && u.x * v.x + u.y * v.y > 0;
            };
            if (!smooth(in0, out0) || !smooth(in1, out1))
                continue;
            const std::size_t node = (j + 1) % ca.size();
            const auto vin = linear(in0, in1), vout = linear(out0, out1);
            auto cross = detail::subtract(detail::multiply(vin[0], vout[1]), detail::multiply(vin[1], vout[0]));
            auto dot = detail::add(detail::multiply(vin[0], vout[0]), detail::multiply(vin[1], vout[1]));
            detail::trim(cross);
            detail::trim(dot);
            if (!detail::is_zero(cross))
                out.push_back({HazardKind::smoothness_lost, i, node, {}});
            if (!detail::is_zero(dot)) {
                auto r = only_interior(to_roots(detail::roots01(dot, tolerance)));
                if (interior(r))
                    out.push_back({HazardKind::cusp, i, node, std::move(r)});
            }
        }
    }
    return out;
}

} // namespace glyphometry
