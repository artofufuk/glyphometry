#pragma once
#include <glyphometry/measure.hpp>
#include <stdexcept>

namespace measure_examples {
using namespace glyphometry;

inline Contour polygon(std::vector<Point> points) {
    Contour c;
    for (std::size_t i = 0; i < points.size(); ++i)
        c.push_back({points[i], points[(i + 1) % points.size()]});
    return c;
}

inline Contour rect(const Rational &x, const Rational &y, const Rational &X, const Rational &Y) {
    return polygon({{x, y}, {X, y}, {X, Y}, {x, Y}});
}

inline Outline shape(std::initializer_list<Contour> cs) {
    Outline o;
    o.contours = cs;
    return o;
}

inline void require(bool value, const char *what) {
    if (!value)
        throw std::runtime_error(what);
}

inline MeasureCertificate run(const Outline &a, const Outline &b = {}, const MeasureLimits &lim = {}) {
    auto r = measure_regions(a, b, lim);
    require(r.certificate.has_value(), "missing measure certificate");
    return std::move(*r.certificate);
}

inline void contains(const MeasureInterval &i, Rational actual) {
    require(i.lower <= actual && actual <= i.upper, "analytic value outside interval");
}

inline void exact(const MeasureInterval &i, Rational actual) {
    require(i.lower == actual && i.upper == actual, "expected singleton analytic interval");
}
} // namespace measure_examples
