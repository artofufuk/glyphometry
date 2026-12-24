#include <glyphometry/glyph_math.hpp>

#include "quadratic_contour.hpp"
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

// The quadratic through the meeting point of the end tangents of a cubic
// piece, when that point lies ahead of both ends.
std::optional<Point> tangent_control(const Segment &p) {
    Point d0 = minus(p[1], p[0]), d3 = minus(p[3], p[2]);
    if (is_zero(d0))
        d0 = minus(p[2], p[0]);
    if (is_zero(d3))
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
        while (need > allowed * Rational(boost::multiprecision::cpp_int(n) * n * n * n * n * n)) {
            if (++n > max_pieces)
                return std::nullopt;
        }
        std::vector<Rational> at;
        for (unsigned k = 1; k < n; ++k)
            at.emplace_back(k, n);
        for (const auto &p : split_at(s, at)) {
            const Point control{(3 * p[1].x + 3 * p[2].x - p[0].x - p[3].x) / 4,
                                (3 * p[1].y + 3 * p[2].y - p[0].y - p[3].y) / 4};
            r.push_back({p[0], control, p[3]});
        }
    }
    return r;
}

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
        const auto parts = split_at(s, params);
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
    return detail::quadratic_contour(points.size(),
        [&](std::size_t i) -> const Point & { return points[i].point; },
        [&](std::size_t i) { return points[i].on_curve; }, false);
}

} // namespace glyphometry
