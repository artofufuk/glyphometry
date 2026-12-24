#include <glyphometry/glyph_math.hpp>

#include "polynomial.hpp"
#include "segment_math.hpp"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

namespace glyphometry {

using namespace detail;

namespace {

// The filled intervals between crossings in increasing order, by the nonzero
// rule. Each crossing counts at the middle of its enclosure.
template <class Span, class Crossing>
std::vector<Span> filled_spans(const std::vector<Crossing> &crossings, Rational Crossing::*lower,
                               Rational Crossing::*upper) {
    std::vector<Span> spans;
    int winding = 0;
    double start = 0;
    for (const auto &c : crossings) {
        if (c.direction == 0)
            continue;
        const double at = 0.5 * ((c.*lower).template convert_to<double>() + (c.*upper).template convert_to<double>());
        const int before = std::exchange(winding, winding + c.direction);
        if (before == 0)
            start = at;
        else if (winding == 0 && at > start)
            spans.push_back({start, at});
    }
    return spans;
}

} // namespace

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
                out.push_back({ci, i, t, t, x, x, (sign_beside(p, t, true) - sign_beside(p, t, false)) / 2});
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

std::vector<HorizontalSpan> horizontal_spans(const Outline &outline, const Rational &y,
                                             const Rational &tolerance) {
    return filled_spans<HorizontalSpan>(crossings(outline, y, tolerance), &Crossing::x_lower, &Crossing::x_upper);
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
    return filled_spans<VerticalSpan>(vertical_crossings(outline, x, tolerance), &RayCrossing::s_lower,
                                      &RayCrossing::s_upper);
}

} // namespace glyphometry
