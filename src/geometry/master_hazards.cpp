// Exact analysis of the whole interpolation path between two masters. Every
// quantity checked here is a polynomial of degree at most two in t, so each
// statement holds for every t in [0,1], not just for sampled instances.

#include <glyphometry/glyph_math.hpp>
#include <glyphometry/measure.hpp>
#include "polynomial.hpp"

#include <algorithm>

namespace glyphometry {
namespace {

using detail::Polynomial;

Roots to_roots(const detail::RootSet &s) { return Roots{s.exact, s.enclosed}; }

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
std::array<Polynomial, 2> linear(const Point &u0, const Point &u1) {
    return {Polynomial{u0.x, u1.x - u0.x}, Polynomial{u0.y, u1.y - u0.y}};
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
    }
    return "unknown";
}

std::optional<std::vector<Hazard>> interpolation_hazards(const Outline &a, const Outline &b,
                                                         const Rational &tolerance) {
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
