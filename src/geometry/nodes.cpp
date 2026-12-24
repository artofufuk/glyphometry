#include <glyphometry/glyph_math.hpp>

#include "polynomial.hpp"
#include "segment_math.hpp"

#include <cmath>
#include <cstddef>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace glyphometry {

using namespace detail;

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
        const Point in = end_direction(a), out = start_direction(b);
        if (is_zero(in) || is_zero(out) || cross(in, out) != 0) {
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

        const Point in = end_direction(a), out = start_direction(b);
        if (!is_zero(in) && !is_zero(out)) {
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

} // namespace glyphometry
