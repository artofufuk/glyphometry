#include <glyphometry/glyph_math.hpp>

#include "polynomial.hpp"
#include "segment_math.hpp"

#include <algorithm>
#include <utility>

namespace glyphometry {

using namespace detail;

namespace {

// Roots of p in (0,1) where p changes sign.
Roots sign_changes(const detail::Polynomial &p, const Rational &tolerance) {
    Roots r;
    if (detail::is_zero(p))
        return r;
    const auto found = detail::roots01(p, tolerance);
    for (const auto &t : found.exact)
        if (t > 0 && t < 1 && sign_beside(p, t, false) != sign_beside(p, t, true))
            r.exact.push_back(t);
    for (const auto &i : found.enclosed)
        if (sign(detail::evaluate(p, i[0])) != sign(detail::evaluate(p, i[1])))
            r.enclosed.push_back(i);
    return r;
}

void merge(Roots &into, Roots from) {
    into.exact.insert(into.exact.end(), from.exact.begin(), from.exact.end());
    into.enclosed.insert(into.enclosed.end(), from.enclosed.begin(), from.enclosed.end());
    std::sort(into.exact.begin(), into.exact.end());
    into.exact.erase(std::unique(into.exact.begin(), into.exact.end()), into.exact.end());
    std::sort(into.enclosed.begin(), into.enclosed.end());
}

} // namespace

Roots extrema(const Segment &s, const Rational &tolerance) {
    require_segment(s);
    Roots r;
    for (const auto axis : {&Point::x, &Point::y})
        merge(r, sign_changes(detail::derivative(detail::from_bezier(coordinates(s, axis))), tolerance));
    return r;
}

Roots inflections(const Segment &s, const Rational &tolerance) {
    require_segment(s);
    const auto dx = detail::derivative(detail::from_bezier(coordinates(s, &Point::x)));
    const auto dy = detail::derivative(detail::from_bezier(coordinates(s, &Point::y)));
    const auto c = detail::subtract(detail::multiply(dx, detail::derivative(dy)), detail::multiply(dy, detail::derivative(dx)));
    return sign_changes(c, tolerance);
}

ExtremaSplit with_extrema(const Contour &c) {
    ExtremaSplit r;
    for (const auto &s : c) {
        const auto e = extrema(s);
        r.unresolved += e.enclosed.size();
        r.added += e.exact.size();
        for (auto &piece : split_at(s, e.exact))
            r.contour.push_back(std::move(piece));
    }
    return r;
}

OutlineExtremaSplit with_extrema(const Outline &outline) {
    OutlineExtremaSplit result;
    result.outline.units_per_em = outline.units_per_em;
    result.outline.frame = outline.frame;
    for (const auto &c : outline.contours) {
        auto s = with_extrema(c);
        result.outline.contours.push_back(std::move(s.contour));
        result.added += s.added;
        result.unresolved += s.unresolved;
    }
    return result;
}

} // namespace glyphometry
