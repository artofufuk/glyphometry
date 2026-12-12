#include "winding.hpp"
#include "polynomial.hpp"

#include <algorithm>

namespace glyphometry::detail {
namespace {

Polynomial relative(const Segment &s, const Point &q, Rational Point::*axis) {
    std::vector<Rational> controls;
    controls.reserve(s.size());
    for (const auto &p : s)
        controls.push_back(p.*axis - q.*axis);
    return from_bezier(controls);
}

bool common_root(const Polynomial &x, const Polynomial &y) {
    // Endpoints are handled by the caller. The logarithmic derivative
    // of g has a positive simple pole at each distinct real zero of g.
    const auto g = gcd(x, y);
    return is_zero(g) || (g.size() > 1 && cauchy_index(derivative(g), g) > 0);
}

} // namespace

std::optional<int> ray_winding(const Segment &s, const Point &q) {
    const auto &a = s.front();
    const auto &b = s.back();
    if (q == a || q == b)
        return std::nullopt;
    const auto [bottom, top] =
        std::minmax_element(s.begin(), s.end(), [](const Point &u, const Point &v) { return u.y < v.y; });
    if (q.y < bottom->y || q.y > top->y)
        return 0;
    const auto [left, right] =
        std::minmax_element(s.begin(), s.end(), [](const Point &u, const Point &v) { return u.x < v.x; });
    if (q.x > right->x)
        return 0;
    const int change = (b.y > q.y) - (a.y > q.y);
    if (q.x < left->x)
        return change;
    if (s.size() == 2) {
        const Rational side = (b.x - a.x) * (q.y - a.y) - (b.y - a.y) * (q.x - a.x);
        if (side == 0)
            return std::nullopt;
        return change * side > 0 ? change : 0;
    }

    const auto x = relative(s, q, &Point::x);
    const auto y = relative(s, q, &Point::y);
    if (common_root(x, y))
        return std::nullopt;
    if (is_zero(y))
        return 0;

    // At either end the first nonzero Bernstein coefficient, read inwards,
    // gives the side just inside the parameter interval.
    const auto off = [&](const Point &p) { return p.y != q.y; };
    const bool start_above = std::find_if(s.begin(), s.end(), off)->y > q.y;
    const bool end_above = std::find_if(s.rbegin(), s.rend(), off)->y > q.y;
    // For interior crossings, height change counts right + left, while
    // the index of x/y counts right - left. Even tangencies contribute zero.
    const int interior = (end_above - start_above + cauchy_index(x, y)) / 2;
    const bool start = a.y == q.y && a.x > q.x && start_above;
    const bool end = b.y == q.y && b.x > q.x && end_above;
    return interior + start - end;
}

} // namespace glyphometry::detail
