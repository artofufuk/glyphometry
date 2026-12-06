#include <glyphometry/fast_math.hpp>
#include <glyphometry/glyph_math.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace glyphometry {
namespace {

using boost::multiprecision::cpp_int;

void require_segment(const Segment &s) {
    if (s.size() < 2 || s.size() > 4)
        throw std::invalid_argument("Expected a line, quadratic or cubic segment");
}

std::size_t validate_and_count(const Outline &o) {
    std::size_t count = 0;
    for (const auto &c : o.contours)
        for (const auto &s : c) {
            require_segment(s);
            ++count;
        }
    return count;
}

Point minus(const Point &a, const Point &b) { return {a.x - b.x, a.y - b.y}; }
Rational dot(const Point &a, const Point &b) { return a.x * b.x + a.y * b.y; }
Rational norm2(const Point &a) { return dot(a, a); }

Rational project_to_chord_dist2(const Point &p, const Point &q0, const Point &q1) {
    const Point d = minus(q1, q0);
    const Rational len2 = norm2(d);
    Rational t = len2 == 0 ? Rational(0) : dot(minus(p, q0), d) / len2;
    t = std::clamp(t, Rational(0), Rational(1));
    const Point proj{q0.x + d.x * t, q0.y + d.y * t};
    return norm2(minus(p, proj));
}

Rational chord_deviation2(const Segment &q) {
    if (q.size() <= 2)
        return 0;
    const std::size_t m = q.size() - 1;
    Rational dev = 0;
    for (std::size_t j = 1; j < m; ++j) {
        const Rational w(j, m);
        const Point chord_pt{q.front().x + (q.back().x - q.front().x) * w,
                             q.front().y + (q.back().y - q.front().y) * w};
        dev = std::max(dev, norm2(minus(q[j], chord_pt)));
    }
    return dev;
}

Rational sqrt_lower(const Rational &v, unsigned bits) {
    if (v <= 0)
        return 0;
    const cpp_int p = numerator(v), q = denominator(v);
    const cpp_int scale = cpp_int(1) << bits;
    const cpp_int s = boost::multiprecision::sqrt(p * q * scale * scale);
    return Rational(s, q * scale);
}

Rational sqrt_upper(const Rational &v, unsigned bits) {
    if (v <= 0)
        return 0;
    const cpp_int p = numerator(v), q = denominator(v);
    const cpp_int scale = cpp_int(1) << bits;
    const cpp_int target = p * q * scale * scale;
    const cpp_int s = boost::multiprecision::sqrt(target);
    if (s * s == target)
        return Rational(s, q * scale);
    return Rational(s + 1, q * scale);
}

unsigned sqrt_precision_bits(const Rational &tolerance) {
    unsigned bits = 64;
    const Rational target = tolerance / 4;
    while (Rational(cpp_int(1), cpp_int(1) << bits) > target)
        bits += 8;
    return bits;
}

} // namespace

std::optional<HausdorffResult> directed_hausdorff(const Outline &a, const Outline &b, const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Hausdorff tolerance must be positive");
    const std::size_t count_a = validate_and_count(a);
    const std::size_t count_b = validate_and_count(b);
    if (count_a == 0 || count_b == 0)
        return std::nullopt;

    const FastOutline fast_b(b);
    const Rational half_tol = tolerance / 2;
    const Rational half_tol2 = half_tol * half_tol;
    const Rational nearest_tol = half_tol / 4;
    const Rational refine_span(1, 1 << 14);

    // Untrusted fast_b oracle -> exact point guaranteed to lie on b.
    const auto exact_point_on_b = [&](const Point &query) -> Point {
        const auto fn = fast_b.nearest(query.x.convert_to<double>(), query.y.convert_to<double>());
        if (!fn || fn->contour >= b.contours.size() || fn->segment >= b.contours[fn->contour].size()) {
            for (const auto &c : b.contours)
                if (!c.empty())
                    return c.front().front();
        }
        const double t = std::isfinite(fn->t) ? std::clamp(fn->t, 0.0, 1.0) : 0.0;
        const long long num = std::clamp<long long>(std::llround(t * (1LL << 20)), 0, 1LL << 20);
        const Rational t_rat(num, 1LL << 20);
        return evaluate(b.contours[fn->contour][fn->segment], t_rat);
    };

    struct Best {
        std::size_t ci = 0, si = 0;
        Rational t{};
        Point pt;
        Rational d2_lower{}, d2_upper{};
        bool valid = false;
    } best;

    const auto offer = [&](std::size_t ci, std::size_t si, const Rational &t, const Point &pt) {
        if (best.valid) {
            const auto fn = fast_b.nearest(pt.x.convert_to<double>(), pt.y.convert_to<double>());
            if (fn && std::isfinite(fn->distance)) {
                const double cur_best = std::sqrt(best.d2_lower.convert_to<double>());
                if (std::isfinite(cur_best)) {
                    const double margin = 1e-5 + 1e-5 * cur_best;
                    if (fn->distance + margin < cur_best)
                        return;
                }
            }
        }
        const auto nr = nearest(b, pt, nearest_tol);
        if (!nr)
            return;
        if (!best.valid || nr->distance2_lower > best.d2_lower ||
            (nr->distance2_lower == best.d2_lower && nr->distance2_upper < best.d2_upper)) {
            best = {ci, si, t, pt, nr->distance2_lower, nr->distance2_upper, true};
        }
    };

    // Certify segment endpoints first (first endpoint unconditionally initializes best).
    for (std::size_t ci = 0; ci < a.contours.size(); ++ci)
        for (std::size_t si = 0; si < a.contours[ci].size(); ++si) {
            const auto &s = a.contours[ci][si];
            offer(ci, si, 0, s.front());
            offer(ci, si, 1, s.back());
        }

    const auto piece_upper = [&](const Segment &s, const Rational &lo, const Rational &hi) {
        const auto witness_bound = [&](const Point &w) {
            Rational mx = norm2(minus(s[0], w));
            for (std::size_t k = 1; k < s.size(); ++k)
                mx = std::max(mx, norm2(minus(s[k], w)));
            return mx;
        };
        const Point m{(s.front().x + s.back().x) / 2, (s.front().y + s.back().y) / 2};
        Rational upper = std::min({
            witness_bound(exact_point_on_b(s.front())),
            witness_bound(exact_point_on_b(s.back())),
            witness_bound(exact_point_on_b(m)),
        });
        const auto fn0 = fast_b.nearest(s.front().x.convert_to<double>(), s.front().y.convert_to<double>());
        const auto fn1 = fast_b.nearest(s.back().x.convert_to<double>(), s.back().y.convert_to<double>());
        if (fn0 && fn1 && fn0->contour < b.contours.size() && fn0->contour == fn1->contour &&
            fn0->segment < b.contours[fn0->contour].size() && fn0->segment == fn1->segment) {
            const Segment &sb = b.contours[fn0->contour][fn0->segment];
            if (sb.size() == 2) {
                Rational m2 = 0;
                for (const auto &pk : s)
                    m2 = std::max(m2, project_to_chord_dist2(pk, sb[0], sb[1]));
                upper = std::min(upper, m2);
            } else if (std::isfinite(fn0->t) && std::isfinite(fn1->t)) {
                const long long qlo = std::clamp<long long>(std::llround(std::min(fn0->t, fn1->t) * (1LL << 16)), 0, 1LL << 16);
                const long long qhi = std::clamp<long long>(std::llround(std::max(fn0->t, fn1->t) * (1LL << 16)), 0, 1LL << 16);
                if (qlo < qhi) {
                    const Segment q = subsegment(sb, Rational(qlo, 1LL << 16), Rational(qhi, 1LL << 16));
                    Rational m2 = 0;
                    for (const auto &pk : s)
                        m2 = std::max(m2, project_to_chord_dist2(pk, q.front(), q.back()));
                    const Rational d2_dev = chord_deviation2(q);
                    const Rational u_lin = sqrt_upper(m2, 32) + sqrt_upper(d2_dev, 32);
                    upper = std::min(upper, Rational(u_lin * u_lin));
                }
            }
        }
        if (hi - lo < refine_span && upper > best.d2_lower) {
            if (const auto nr = nearest(b, m, nearest_tol))
                upper = std::min(upper, witness_bound(nr->point));
        }
        return upper;
    };

    struct Piece {
        Rational upper;
        std::size_t contour, segment;
        Rational lo, hi;
        Segment controls;
    };
    const auto earlier = [](const Piece &x, const Piece &y) { return x.upper < y.upper; };

    std::vector<Piece> heap;
    for (std::size_t ci = 0; ci < a.contours.size(); ++ci)
        for (std::size_t si = 0; si < a.contours[ci].size(); ++si) {
            const auto &s = a.contours[ci][si];
            bool exact_match = false;
            const Segment rev_s = reversed(s);
            for (const auto &cb : b.contours) {
                for (const auto &sb : cb) {
                    if (s == sb || rev_s == sb) {
                        exact_match = true;
                        break;
                    }
                }
                if (exact_match)
                    break;
            }
            if (exact_match)
                continue;
            const Rational upper = piece_upper(s, 0, 1);
            if (upper > best.d2_lower) {
                heap.push_back({upper, ci, si, 0, 1, s});
                std::push_heap(heap.begin(), heap.end(), earlier);
            }
        }

    for (std::size_t steps = 0; !heap.empty() && steps < 50000 && heap.size() < 60000; ++steps) {
        const Rational U = heap.front().upper;
        const Rational L = best.d2_lower;
        if (U <= L || U - L <= half_tol2 || (L > 0 && (U - L) * (U - L) <= 4 * L * half_tol2))
            break;

        std::pop_heap(heap.begin(), heap.end(), earlier);
        Piece p = std::move(heap.back());
        heap.pop_back();

        const Rational mid = (p.lo + p.hi) / 2;
        auto [l, r] = split(p.controls, Rational(1, 2));
        offer(p.contour, p.segment, mid, l.back());
        const auto push_half = [&](Segment seg, const Rational &lo, const Rational &hi) {
            const Rational upper = piece_upper(seg, lo, hi);
            if (upper > best.d2_lower) {
                heap.push_back({upper, p.contour, p.segment, lo, hi, std::move(seg)});
                std::push_heap(heap.begin(), heap.end(), earlier);
            }
        };
        push_half(std::move(l), p.lo, mid);
        push_half(std::move(r), mid, p.hi);
    }

    const Rational d2_lower = best.d2_lower;
    const Rational d2_upper = std::max(best.d2_upper, heap.empty() ? Rational(0) : heap.front().upper);
    const unsigned bits = sqrt_precision_bits(tolerance);

    return HausdorffResult{
        best.ci,
        best.si,
        best.t,
        best.pt,
        false,
        d2_lower,
        d2_upper,
        sqrt_lower(d2_lower, bits),
        sqrt_upper(d2_upper, bits),
    };
}

std::optional<HausdorffResult> hausdorff_distance(const Outline &a, const Outline &b, const Rational &tolerance) {
    const auto ab = directed_hausdorff(a, b, tolerance);
    const auto ba = directed_hausdorff(b, a, tolerance);
    if (!ab || !ba)
        return std::nullopt;
    const bool from_b = ba->distance2_lower > ab->distance2_lower;
    const HausdorffResult &witness = from_b ? *ba : *ab;
    return HausdorffResult{
        witness.contour,
        witness.segment,
        witness.t,
        witness.point,
        from_b,
        std::max(ab->distance2_lower, ba->distance2_lower),
        std::max(ab->distance2_upper, ba->distance2_upper),
        std::max(ab->lower, ba->lower),
        std::max(ab->upper, ba->upper),
    };
}

} // namespace glyphometry
