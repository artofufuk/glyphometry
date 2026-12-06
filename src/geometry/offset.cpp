#include <glyphometry/glyph_math.hpp>
#include "bezier_split.hpp"
#include "polynomial.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

namespace glyphometry {
namespace {

using boost::multiprecision::cpp_int;

Rational absolute(const Rational &v) { return v < 0 ? -v : v; }
Point minus(const Point &a, const Point &b) { return {a.x - b.x, a.y - b.y}; }
Point plus(const Point &a, const Point &b) { return {a.x + b.x, a.y + b.y}; }
Point scale_pt(const Point &p, const Rational &s) { return {p.x * s, p.y * s}; }
Rational cross(const Point &a, const Point &b) { return a.x * b.y - a.y * b.x; }
Rational dot(const Point &a, const Point &b) { return a.x * b.x + a.y * b.y; }
Rational norm2(const Point &a) { return dot(a, a); }

std::vector<Rational> xs(const Segment &s) {
    std::vector<Rational> out;
    out.reserve(s.size());
    for (const auto &p : s)
        out.push_back(p.x);
    return out;
}

std::vector<Rational> ys(const Segment &s) {
    std::vector<Rational> out;
    out.reserve(s.size());
    for (const auto &p : s)
        out.push_back(p.y);
    return out;
}

bool all_controls_equal(const Segment &s) {
    for (std::size_t i = 1; i < s.size(); ++i)
        if (s[i] != s[0])
            return false;
    return true;
}

void div_one_minus_t(detail::Polynomial &p) {
    if (p.size() <= 1)
        return;
    detail::Polynomial q(p.size() - 1);
    q[0] = p[0];
    for (std::size_t i = 1; i < q.size(); ++i)
        q[i] = p[i] + q[i - 1];
    detail::trim(q);
    p = std::move(q);
}

std::pair<detail::Polynomial, detail::Polynomial> reduced_hodograph(const Segment &base) {
    auto Tx = detail::derivative(detail::from_bezier(xs(base)));
    auto Ty = detail::derivative(detail::from_bezier(ys(base)));
    detail::trim(Tx);
    detail::trim(Ty);
    while (detail::evaluate(Tx, 0) == 0 && detail::evaluate(Ty, 0) == 0 &&
           (Tx.size() > 1 || Ty.size() > 1)) {
        if (Tx.size() > 1) {
            Tx.erase(Tx.begin());
            detail::trim(Tx);
        }
        if (Ty.size() > 1) {
            Ty.erase(Ty.begin());
            detail::trim(Ty);
        }
    }
    while (detail::evaluate(Tx, 1) == 0 && detail::evaluate(Ty, 1) == 0 &&
           (Tx.size() > 1 || Ty.size() > 1)) {
        div_one_minus_t(Tx);
        div_one_minus_t(Ty);
    }
    return {std::move(Tx), std::move(Ty)};
}

bool certify_offset_piece(const Segment &base, const Segment &cand, const Rational &d, const Rational &eps) {
    if (d == 0)
        return cand == base;
    // Fast floating-point pre-filter at interior points; rejects bad candidates
    // before building degree-16 exact polynomials. Every accepted piece still
    // passes the full Rational positive_on_01 proof below.
    {
        const double dd = d.convert_to<double>();
        const double e_lim = std::min(eps.convert_to<double>(), std::abs(dd) / 2.0);
        const double tol2 = e_lim * e_lim * 1.05;
        auto eval_pt_deriv = [](const Segment &s, double t) -> std::pair<std::pair<double, double>, std::pair<double, double>> {
            const std::size_t n = s.size() - 1;
            double px[4], py[4];
            for (std::size_t i = 0; i <= n; ++i) {
                px[i] = s[i].x.convert_to<double>();
                py[i] = s[i].y.convert_to<double>();
            }
            double vx[4], vy[4];
            for (std::size_t i = 0; i < n; ++i) {
                vx[i] = static_cast<double>(n) * (px[i + 1] - px[i]);
                vy[i] = static_cast<double>(n) * (py[i + 1] - py[i]);
            }
            const double u = 1.0 - t;
            for (std::size_t r = 1; r <= n; ++r)
                for (std::size_t i = 0; i <= n - r; ++i) {
                    px[i] = u * px[i] + t * px[i + 1];
                    py[i] = u * py[i] + t * py[i + 1];
                }
            for (std::size_t r = 1; r < n; ++r)
                for (std::size_t i = 0; i < n - r; ++i) {
                    vx[i] = u * vx[i] + t * vx[i + 1];
                    vy[i] = u * vy[i] + t * vy[i + 1];
                }
            return {{px[0], py[0]}, {vx[0], vy[0]}};
        };
        if (std::isfinite(dd) && std::isfinite(tol2)) {
            for (const double t : {0.125, 0.25, 0.5, 0.75, 0.875}) {
                const auto [bp, bd] = eval_pt_deriv(base, t);
                const auto [qp, qd] = eval_pt_deriv(cand, t);
                (void)qd;
                const double speed = std::hypot(bd.first, bd.second);
                if (speed > 0 && std::isfinite(speed)) {
                    const double ox = bp.first - dd * bd.second / speed;
                    const double oy = bp.second + dd * bd.first / speed;
                    const double err2 = (qp.first - ox) * (qp.first - ox) + (qp.second - oy) * (qp.second - oy);
                    if (err2 > tol2)
                        return false;
                }
            }
        }
    }
    const Rational eps_p = std::min<Rational>(eps, absolute(d) / 2);
    auto [Tx, Ty] = reduced_hodograph(base);
    if (detail::is_zero(Tx) && detail::is_zero(Ty))
        return false;
    const detail::Polynomial Nx = detail::subtract({0}, Ty);
    const detail::Polynomial &Ny = Tx;
    const detail::Polynomial s = detail::add(detail::multiply(Tx, Tx), detail::multiply(Ty, Ty));
    if (!detail::positive_on_01(s))
        return false;
    const detail::Polynomial Bx = detail::from_bezier(xs(base));
    const detail::Polynomial By = detail::from_bezier(ys(base));
    const detail::Polynomial Qx = detail::from_bezier(xs(cand));
    const detail::Polynomial Qy = detail::from_bezier(ys(cand));
    const detail::Polynomial Dx = detail::subtract(Qx, Bx);
    const detail::Polynomial Dy = detail::subtract(Qy, By);
    const detail::Polynomial A =
        detail::multiply({2 * d}, detail::add(detail::multiply(Dx, Nx), detail::multiply(Dy, Ny)));
    if (!detail::positive_on_01(A))
        return false;
    const detail::Polynomial B_poly =
        detail::add(detail::add(detail::multiply(Dx, Dx), detail::multiply(Dy, Dy)), {d * d - eps_p * eps_p});
    const detail::Polynomial P_cert =
        detail::subtract(detail::multiply(A, A), detail::multiply(detail::multiply(B_poly, B_poly), s));
    if (detail::evaluate(P_cert, Rational(1, 4)) <= 0 || detail::evaluate(P_cert, Rational(3, 4)) <= 0)
        return false;
    return detail::positive_on_01(P_cert);
}

cpp_int choose_quantization_scale(const Rational &eps_p) {
    const Rational target = std::min<Rational>(eps_p / 64, Rational(1, 1 << 20));
    unsigned k = 20;
    while (k < 44 && Rational(1, cpp_int(1) << k) > target)
        ++k;
    return cpp_int(1) << k;
}

cpp_int round_nearest_int(const Rational &v) {
    const cpp_int num = boost::multiprecision::numerator(v);
    const cpp_int den = boost::multiprecision::denominator(v);
    if (num >= 0)
        return (2 * num + den) / (2 * den);
    return -((2 * (-num) + den) / (2 * den));
}

Rational quantize_rational(const Rational &v, const cpp_int &scale) {
    return Rational(round_nearest_int(v * scale), scale);
}

Point quantize_point(const Point &p, const cpp_int &scale) {
    return {quantize_rational(p.x, scale), quantize_rational(p.y, scale)};
}

Rational quantized_offset_coord(const Rational &base_coord, const Rational &num_dir, const Rational &s2,
                                const cpp_int &scale) {
    if (num_dir == 0)
        return quantize_rational(base_coord, scale);
    const Rational r = base_coord * scale;
    const Rational v2 = Rational(scale * scale) * num_dir * num_dir / s2;
    const int sgn = num_dir > 0 ? 1 : -1;
    const cpp_int a = boost::multiprecision::numerator(v2);
    const cpp_int b = boost::multiprecision::denominator(v2);
    const cpp_int shift = cpp_int(1) << 64;
    const cpp_int s_int = boost::multiprecision::sqrt((a * shift * shift) / b);
    cpp_int n = round_nearest_int(r + sgn * Rational(s_int, shift));
    const auto geq_threshold = [&](const Rational &thresh) -> bool {
        const Rational diff = thresh - r;
        if (sgn > 0)
            return diff <= 0 || v2 >= diff * diff;
        return diff <= 0 && v2 <= diff * diff;
    };
    while (geq_threshold(Rational(n) + Rational(1, 2)))
        ++n;
    while (!geq_threshold(Rational(n) - Rational(1, 2)))
        --n;
    return Rational(n, scale);
}

Point quantized_offset_point(const Point &p, const Point &reduced_tangent, const Rational &d,
                             const cpp_int &scale) {
    const Rational s2 = norm2(reduced_tangent);
    return {quantized_offset_coord(p.x, -d * reduced_tangent.y, s2, scale),
            quantized_offset_coord(p.y, d * reduced_tangent.x, s2, scale)};
}

Rational approx_inv_sqrt(const Rational &s2) {
    const cpp_int a = boost::multiprecision::numerator(s2);
    const cpp_int b = boost::multiprecision::denominator(s2);
    const unsigned bits_a = boost::multiprecision::msb(a);
    const unsigned bits_b = boost::multiprecision::msb(b);
    const unsigned shift_bits = 64 + (bits_a > bits_b ? (bits_a - bits_b) / 2 + 1 : 0);
    const cpp_int shift = cpp_int(1) << shift_bits;
    const cpp_int s_int = boost::multiprecision::sqrt((b * shift * shift) / a);
    return Rational(s_int, shift);
}

Point offset_point_approx(const Point &p, const Point &tangent_vec, const Rational &d) {
    const Rational inv = d * approx_inv_sqrt(norm2(tangent_vec));
    return {p.x - tangent_vec.y * inv, p.y + tangent_vec.x * inv};
}

Point unit_approx(const Point &v) {
    const Rational inv = approx_inv_sqrt(norm2(v));
    return {v.x * inv, v.y * inv};
}

Rational norm_approx(const Point &v) {
    const Rational s2 = norm2(v);
    if (s2 == 0)
        return 0;
    return s2 * approx_inv_sqrt(s2);
}

bool try_fit_subpiece(const Segment &seg, const Rational &d, const Rational &eps, const cpp_int &scale,
                      Segment &out_cand) {
    auto [Tx, Ty] = reduced_hodograph(seg);
    if (detail::is_zero(Tx) && detail::is_zero(Ty))
        return false;
    const Point T0{detail::evaluate(Tx, 0), detail::evaluate(Ty, 0)};
    const Point T1{detail::evaluate(Tx, 1), detail::evaluate(Ty, 1)};
    if ((T0.x == 0 && T0.y == 0) || (T1.x == 0 && T1.y == 0))
        return false;

    const Point Q0 = quantized_offset_point(seg.front(), T0, d, scale);
    const Point Q3 = quantized_offset_point(seg.back(), T1, d, scale);

    if (seg.size() == 2) {
        Segment cand{Q0, Q3};
        if (certify_offset_piece(seg, cand, d, eps)) {
            out_cand = std::move(cand);
            return true;
        }
        return false;
    }

    const Point Tm{detail::evaluate(Tx, Rational(1, 2)), detail::evaluate(Ty, Rational(1, 2))};
    if (Tm.x == 0 && Tm.y == 0)
        return false;

    // Fast path for collinear controls moving monotonically in one direction.
    if (cross(T0, T1) == 0 && dot(T0, T1) > 0) {
        bool collinear = true;
        for (std::size_t i = 1; i < seg.size(); ++i) {
            if (cross(T0, minus(seg[i], seg.front())) != 0) {
                collinear = false;
                break;
            }
        }
        if (collinear) {
            const Point shift = minus(offset_point_approx(seg.front(), T0, d), seg.front());
            Segment cand;
            cand.reserve(seg.size());
            cand.push_back(Q0);
            for (std::size_t i = 1; i + 1 < seg.size(); ++i)
                cand.push_back(quantize_point(plus(seg[i], shift), scale));
            cand.push_back(Q3);
            if (certify_offset_piece(seg, cand, d, eps)) {
                out_cand = std::move(cand);
                return true;
            }
        }
    }

    // (a) G1 midpoint Hermite fit: alpha0 T0 - alpha1 T1 = (8/3) * (O_d(1/2) - (Q0 + Q3)/2)
    {
        const Rational det = cross(T0, T1);
        if (det != 0) {
            const Point Om = offset_point_approx(evaluate(seg, Rational(1, 2)), Tm, d);
            const Point mid_chord{(Q0.x + Q3.x) / 2, (Q0.y + Q3.y) / 2};
            const Point R = scale_pt(minus(Om, mid_chord), Rational(8, 3));
            const Rational alpha0 = cross(R, T1) / det;
            const Rational alpha1 = cross(R, T0) / det;
            if (alpha0 > 0 && alpha1 > 0) {
                const Point Q1 = quantize_point(plus(Q0, scale_pt(T0, alpha0)), scale);
                const Point Q2 = quantize_point(minus(Q3, scale_pt(T1, alpha1)), scale);
                Segment cand{Q0, Q1, Q2, Q3};
                if (certify_offset_piece(seg, cand, d, eps)) {
                    out_cand = std::move(cand);
                    return true;
                }
            }
        }
    }

    // (b) Frenet-Serret Hermite handle lengths: (1 - d * kappa) * |B'|
    {
        const Point d0 = tangent(seg, 0);
        const Point d1 = tangent(seg, 1);
        if ((d0.x != 0 || d0.y != 0) && (d1.x != 0 || d1.y != 0)) {
            const auto k0 = curvature(seg, 0);
            const auto k1 = curvature(seg, 1);
            const Rational kap0 = k0.cross * approx_inv_sqrt(k0.speed2) / k0.speed2;
            const Rational kap1 = k1.cross * approx_inv_sqrt(k1.speed2) / k1.speed2;
            const Rational f0 = (1 - d * kap0) / 3;
            const Rational f1 = (1 - d * kap1) / 3;
            if (f0 > 0 && f1 > 0) {
                const Point Q1 = quantize_point(plus(Q0, scale_pt(d0, f0)), scale);
                const Point Q2 = quantize_point(minus(Q3, scale_pt(d1, f1)), scale);
                Segment cand{Q0, Q1, Q2, Q3};
                if (certify_offset_piece(seg, cand, d, eps)) {
                    out_cand = std::move(cand);
                    return true;
                }
            }
        }
    }

    // (c) Tiller-Hanson chord/control intersection fallback
    if (seg.size() == 3) {
        const Rational det = cross(T0, T1);
        if (det != 0) {
            const Rational a = cross(minus(Q3, Q0), T1) / det;
            const Point Qm = quantize_point(plus(Q0, scale_pt(T0, a)), scale);
            Segment cand{Q0, Qm, Q3};
            if (certify_offset_piece(seg, cand, d, eps)) {
                out_cand = std::move(cand);
                return true;
            }
        }
    } else if (seg.size() == 4) {
        const Point e1 = minus(seg[2], seg[1]);
        if (e1.x != 0 || e1.y != 0) {
            const Rational det0 = cross(T0, e1);
            const Rational det1 = cross(e1, T1);
            if (det0 != 0 && det1 != 0) {
                const Point M1 = offset_point_approx(seg[1], e1, d);
                const Rational a = cross(minus(M1, Q0), e1) / det0;
                const Rational c = cross(minus(Q3, M1), e1) / det1;
                const Point Q1 = quantize_point(plus(Q0, scale_pt(T0, a)), scale);
                const Point Q2 = quantize_point(minus(Q3, scale_pt(T1, c)), scale);
                Segment cand{Q0, Q1, Q2, Q3};
                if (certify_offset_piece(seg, cand, d, eps)) {
                    out_cand = std::move(cand);
                    return true;
                }
            }
        }
    }

    return false;
}

bool subdivide_offset(const Segment &seg, const Rational &d, const Rational &eps, const cpp_int &scale,
                      unsigned depth, unsigned max_depth, std::vector<Segment> &out) {
    Segment cand;
    if (try_fit_subpiece(seg, d, eps, scale, cand)) {
        out.push_back(std::move(cand));
        return true;
    }
    if (depth >= max_depth)
        return false;
    const auto [left, right] = detail::halves(seg);
    return subdivide_offset(left, d, eps, scale, depth + 1, max_depth, out) &&
           subdivide_offset(right, d, eps, scale, depth + 1, max_depth, out);
}

std::vector<Rational> interior_split_params(const Segment &segment) {
    struct CutParam {
        Rational t;
        bool exact;
    };
    std::vector<CutParam> raw;
    const Rational root_tol(1, 1 << 20);
    const auto add_roots = [&](const Roots &r) {
        for (const auto &t : r.exact)
            if (t > 0 && t < 1)
                raw.push_back({t, true});
        for (const auto &i : r.enclosed) {
            const Rational m = (i[0] + i[1]) / 2;
            if (m > 0 && m < 1)
                raw.push_back({m, false});
        }
    };

    const auto si = self_intersection(segment, root_tol);
    if (si.kind == SelfIntersection::Kind::cusp) {
        const Rational c = (si.s[0] + si.s[1]) / 2;
        if (c > 0 && c < 1)
            raw.push_back({c, si.exact});
    }
    if (segment.size() == 4)
        add_roots(inflections(segment, root_tol));
    add_roots(extrema(segment, root_tol));

    // Also include common roots of (Tx, Ty) so even-order stationary points are split.
    const auto Tx = detail::derivative(detail::from_bezier(xs(segment)));
    const auto Ty = detail::derivative(detail::from_bezier(ys(segment)));
    const auto g = detail::gcd(Tx, Ty);
    if (g.size() > 1) {
        const auto gr = detail::roots01(g, root_tol);
        for (const auto &t : gr.exact)
            if (t > 0 && t < 1)
                raw.push_back({t, true});
        for (const auto &i : gr.enclosed) {
            const Rational m = (i[0] + i[1]) / 2;
            if (m > 0 && m < 1)
                raw.push_back({m, false});
        }
    }

    std::sort(raw.begin(), raw.end(), [](const CutParam &a, const CutParam &b) {
        return a.t < b.t || (a.t == b.t && a.exact && !b.exact);
    });

    const Rational min_sep(1, 1000000000000LL);
    std::vector<CutParam> filtered;
    for (const auto &c : raw) {
        if (c.t <= min_sep || 1 - c.t <= min_sep)
            continue;
        if (!filtered.empty() && c.t - filtered.back().t <= min_sep) {
            if (c.exact && !filtered.back().exact)
                filtered.back() = c;
            continue;
        }
        filtered.push_back(c);
    }
    std::vector<Rational> cuts;
    cuts.reserve(filtered.size());
    for (const auto &c : filtered)
        cuts.push_back(c.t);
    return cuts;
}

std::vector<Segment> split_at_params(const Segment &s, const std::vector<Rational> &cuts) {
    std::vector<Segment> pieces;
    Segment rest = s;
    Rational done = 0;
    for (const auto &t : cuts) {
        auto [left, right] = split(rest, (t - done) / (1 - done));
        pieces.push_back(std::move(left));
        rest = std::move(right);
        done = t;
    }
    pieces.push_back(std::move(rest));
    return pieces;
}

bool certify_arc_piece(const Point &center, const Rational &r, const Segment &cand, const Rational &tol) {
    const detail::Polynomial Dx = detail::subtract(detail::from_bezier(xs(cand)), {center.x});
    const detail::Polynomial Dy = detail::subtract(detail::from_bezier(ys(cand)), {center.y});
    const detail::Polynomial dist2 = detail::add(detail::multiply(Dx, Dx), detail::multiply(Dy, Dy));
    const Rational r_min = std::max<Rational>(Rational(0), r - tol / 2);
    const Rational r_max = r + tol / 2;
    const bool lo_ok =
        r_min == 0 ? detail::positive_on_01(dist2) : detail::positive_on_01(detail::subtract(dist2, {r_min * r_min}));
    if (!lo_ok)
        return false;
    return detail::positive_on_01(detail::subtract({r_max * r_max}, dist2));
}

bool certified_arc_impl(const Point &center, const Rational &r, const Point &p0, const Point &p1, int turn_sign,
                        const Rational &tol, const cpp_int &scale, unsigned depth, std::vector<Segment> &out) {
    if (p0 == p1)
        return true;
    const Point v0 = minus(p0, center);
    const Point v1 = minus(p1, center);
    if ((v0.x == 0 && v0.y == 0) || (v1.x == 0 && v1.y == 0))
        return false;
    const Rational c = turn_sign * cross(v0, v1);
    const Rational dd = dot(v0, v1);

    const auto split_arc = [&]() -> bool {
        if (depth >= 12)
            return false;
        Point w;
        if (c == 0 && dd < 0) {
            w = {-turn_sign * v0.y, turn_sign * v0.x};
        } else {
            const Point u0 = unit_approx(v0);
            const Point u1 = unit_approx(v1);
            w = plus(u0, u1);
            if (c < 0)
                w = {-w.x, -w.y};
            if (w.x == 0 && w.y == 0)
                w = {-turn_sign * v0.y, turn_sign * v0.x};
        }
        const Point u_mid = unit_approx(w);
        const Point p_mid = quantize_point(plus(center, scale_pt(u_mid, r)), scale);
        return certified_arc_impl(center, r, p0, p_mid, turn_sign, tol, scale, depth + 1, out) &&
               certified_arc_impl(center, r, p_mid, p1, turn_sign, tol, scale, depth + 1, out);
    };

    if (c < 0 || dd < 0)
        return split_arc();

    const Point u0 = unit_approx(v0);
    const Point u1 = unit_approx(v1);
    const Rational sin_phi = norm_approx(minus(u1, u0)) / 2;
    const Rational cos_phi = norm_approx(plus(u1, u0)) / 2;
    if (1 + cos_phi > 0) {
        const Rational L = (Rational(4, 3) * r * sin_phi) / (1 + cos_phi);
        const Point t0{-turn_sign * u0.y, turn_sign * u0.x};
        const Point t1{-turn_sign * u1.y, turn_sign * u1.x};
        const Point q1 = quantize_point(plus(p0, scale_pt(t0, L)), scale);
        const Point q2 = quantize_point(minus(p1, scale_pt(t1, L)), scale);
        Segment cand{p0, q1, q2, p1};
        if (certify_arc_piece(center, r, cand, tol)) {
            out.push_back(std::move(cand));
            return true;
        }
    }

    Segment chord{p0, p1};
    if (certify_arc_piece(center, r, chord, tol)) {
        out.push_back(std::move(chord));
        return true;
    }

    return split_arc();
}

std::optional<std::vector<Segment>> certified_arc(const Point &center, const Rational &r, const Point &p0,
                                                  const Point &p1, int turn_sign, const Rational &tolerance,
                                                  const cpp_int &scale) {
    std::vector<Segment> out;
    if (!certified_arc_impl(center, r, p0, p1, turn_sign, tolerance, scale, 0, out))
        return std::nullopt;
    return out;
}

std::pair<Point, Point> segment_end_tangents(const Segment &s) {
    auto [Tx, Ty] = reduced_hodograph(s);
    return {{detail::evaluate(Tx, 0), detail::evaluate(Ty, 0)},
            {detail::evaluate(Tx, 1), detail::evaluate(Ty, 1)}};
}

std::vector<Rational> cusp_split_params(const Segment &segment) {
    struct CutParam {
        Rational t;
        bool exact;
    };
    std::vector<CutParam> raw;
    const Rational root_tol(1, 1 << 20);
    const auto si = self_intersection(segment, root_tol);
    if (si.kind == SelfIntersection::Kind::cusp) {
        const Rational c = (si.s[0] + si.s[1]) / 2;
        if (c > 0 && c < 1)
            raw.push_back({c, si.exact});
    }
    const auto Tx = detail::derivative(detail::from_bezier(xs(segment)));
    const auto Ty = detail::derivative(detail::from_bezier(ys(segment)));
    const auto g = detail::gcd(Tx, Ty);
    if (g.size() > 1) {
        const auto gr = detail::roots01(g, root_tol);
        for (const auto &t : gr.exact)
            if (t > 0 && t < 1)
                raw.push_back({t, true});
        for (const auto &i : gr.enclosed) {
            const Rational m = (i[0] + i[1]) / 2;
            if (m > 0 && m < 1)
                raw.push_back({m, false});
        }
    }
    std::sort(raw.begin(), raw.end(), [](const CutParam &a, const CutParam &b) {
        return a.t < b.t || (a.t == b.t && a.exact && !b.exact);
    });
    const Rational min_sep(1, 1000000000000LL);
    std::vector<Rational> cuts;
    for (const auto &c : raw) {
        if (c.t <= min_sep || 1 - c.t <= min_sep)
            continue;
        if (!cuts.empty() && c.t - cuts.back() <= min_sep)
            continue;
        cuts.push_back(c.t);
    }
    return cuts;
}

} // namespace

std::optional<std::vector<Segment>> offset_curve(const Segment &segment, const Rational &distance,
                                                 const Rational &tolerance, unsigned max_depth) {
    if (segment.size() < 2 || segment.size() > 4)
        throw std::invalid_argument("Expected a line, quadratic or cubic segment");
    if (tolerance <= 0)
        throw std::invalid_argument("Offset tolerance must be positive");
    if (distance == 0)
        return std::vector<Segment>{segment};
    if (all_controls_equal(segment))
        return std::nullopt;

    const Rational eps_p = std::min<Rational>(tolerance, absolute(distance) / 2);
    const cpp_int scale = choose_quantization_scale(eps_p);

    if (segment.size() == 2) {
        std::vector<Segment> out;
        if (!subdivide_offset(segment, distance, tolerance, scale, 0, max_depth, out))
            return std::nullopt;
        return out;
    }

    const auto cuts = interior_split_params(segment);
    const auto pieces = split_at_params(segment, cuts);
    std::vector<Segment> out;
    for (const auto &piece : pieces) {
        if (!subdivide_offset(piece, distance, tolerance, scale, 0, max_depth, out))
            return std::nullopt;
    }
    return out;
}

std::optional<Outline> offset_outline(const Outline &outline, const Rational &distance, OffsetJoin join,
                                      Direction direction, const Rational &tolerance,
                                      const Rational &miter_limit) {
    if (tolerance <= 0)
        throw std::invalid_argument("Offset tolerance must be positive");
    if (miter_limit < 1)
        throw std::invalid_argument("Miter limit must be at least 1");
    for (const auto &contour : outline.contours)
        for (const auto &seg : contour)
            if (seg.size() < 2 || seg.size() > 4)
                throw std::invalid_argument("Expected a line, quadratic or cubic segment");

    if (distance == 0)
        return with_direction(outline, direction);

    const auto norm = with_direction(outline, Direction::postscript);
    if (!norm)
        return std::nullopt;
    if (norm->contours.empty())
        return norm;

    const Rational r = absolute(distance);
    const Rational signed_d = -distance;
    const Rational eps_p = std::min<Rational>(tolerance, r / 2);
    const cpp_int scale = choose_quantization_scale(eps_p);
    const Rational bool_tol = std::min<Rational>({Rational(tolerance / 4), Rational(r / 8), Rational(1, 1024)});

    std::vector<Contour> orig_contours;
    std::vector<Contour> off_contours;
    orig_contours.reserve(norm->contours.size());
    off_contours.reserve(norm->contours.size());

    for (const auto &raw_contour : norm->contours) {
        Contour work;
        for (const auto &seg : raw_contour) {
            if (seg.size() >= 3) {
                const auto cuts = cusp_split_params(seg);
                if (!cuts.empty()) {
                    for (auto &p : split_at_params(seg, cuts))
                        work.push_back(std::move(p));
                    continue;
                }
            }
            work.push_back(seg);
        }
        if (work.empty())
            continue;

        const std::size_t m = work.size();
        std::vector<std::vector<Segment>> pieces(m);
        std::vector<Point> t_start(m), t_end(m);
        for (std::size_t i = 0; i < m; ++i) {
            auto off = offset_curve(work[i], signed_d, tolerance);
            if (!off || off->empty())
                return std::nullopt;
            pieces[i] = std::move(*off);
            const auto [ts, te] = segment_end_tangents(work[i]);
            if ((ts.x == 0 && ts.y == 0) || (te.x == 0 && te.y == 0))
                return std::nullopt;
            t_start[i] = ts;
            t_end[i] = te;
        }

        Contour off_c;
        const auto append_seg = [&](Segment s) {
            if (all_controls_equal(s))
                return;
            if (!off_c.empty() && off_c.back().size() == 2 && s.size() == 2) {
                const Point u = minus(off_c.back()[1], off_c.back()[0]);
                const Point v = minus(s[1], s[0]);
                if (cross(u, v) == 0 && dot(u, v) > 0) {
                    off_c.back()[1] = s[1];
                    return;
                }
            }
            off_c.push_back(std::move(s));
        };
        const auto append_line = [&](const Point &a, const Point &b) {
            if (a != b)
                append_seg({a, b});
        };

        for (std::size_t i = 0; i < m; ++i) {
            for (const auto &s : pieces[i])
                append_seg(s);
            const std::size_t next = (i + 1) % m;
            const Point V = work[i].back();
            const Point &Tin = t_end[i];
            const Point &Tout = t_start[next];
            const Point p0 = pieces[i].back().back();
            const Point p1 = pieces[next].front().front();

            const Rational c = cross(Tin, Tout);
            if (c == 0 && dot(Tin, Tout) > 0)
                continue;

            const bool is_180 = (c == 0 && dot(Tin, Tout) < 0);
            const bool is_gap = (distance > 0) ? (c > 0) : (c < 0);

            if (is_gap || is_180) {
                const int turn_sign = (distance > 0) ? 1 : -1;
                if (join == OffsetJoin::round) {
                    const auto arc = certified_arc(V, r, p0, p1, turn_sign, tolerance, scale);
                    if (!arc)
                        return std::nullopt;
                    for (const auto &s : *arc)
                        append_seg(s);
                } else if (join == OffsetJoin::bevel || is_180) {
                    append_line(p0, p1);
                } else {
                    const Rational alpha = cross(minus(p1, p0), Tout) / c;
                    if (alpha > 0) {
                        const Point M = plus(p0, scale_pt(Tin, alpha));
                        if (norm2(minus(M, V)) <= miter_limit * miter_limit * r * r) {
                            append_line(p0, M);
                            append_line(M, p1);
                        } else {
                            append_line(p0, p1);
                        }
                    } else {
                        append_line(p0, p1);
                    }
                }
            } else {
                append_line(p0, V);
                append_line(V, p1);
            }
        }
        while (off_c.size() >= 2 && off_c.back().size() == 2 && off_c.front().size() == 2) {
            const Point u = minus(off_c.back()[1], off_c.back()[0]);
            const Point v = minus(off_c.front()[1], off_c.front()[0]);
            if (cross(u, v) == 0 && dot(u, v) > 0) {
                off_c.front()[0] = off_c.back()[0];
                off_c.pop_back();
            } else {
                break;
            }
        }

        orig_contours.push_back(std::move(work));
        off_contours.push_back(std::move(off_c));
    }

    if (distance > 0) {
        Outline raw{norm->units_per_em, norm->frame, {}};
        for (auto &c : off_contours)
            if (!c.empty())
                raw.contours.push_back(std::move(c));
        return remove_overlaps(raw, direction, bool_tol);
    }

    Outline cur = *norm;
    for (std::size_t i = 0; i < orig_contours.size(); ++i) {
        if (cur.contours.empty())
            break;
        Outline band{norm->units_per_em, norm->frame, {orig_contours[i]}};
        if (!off_contours[i].empty())
            band.contours.push_back(reversed(off_contours[i]));
        auto next = combine(cur, band, BooleanOp::subtract, Direction::postscript, bool_tol);
        if (!next)
            return std::nullopt;
        cur = std::move(*next);
    }
    if (direction != Direction::postscript) {
        for (auto &c : cur.contours)
            c = reversed(c);
    }
    return cur;
}

} // namespace glyphometry
