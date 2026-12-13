#pragma once

#include <glyphometry/geometry.hpp>
#include <utility>

namespace glyphometry::detail {

// Insert implied on-curve points after the stored points have been varied.
// Preserve zero-length lines between distinct indices for a variable glyph.
// Removing those lines at just one location would change segment numbering.
template <class Position, class OnCurve>
Contour quadratic_contour(std::size_t size, Position point, OnCurve on, bool keep_zero_lines) {
    if (!size)
        return {};
    const auto middle = [](const Point &a, const Point &b) -> Point {
        return {(a.x + b.x) / 2, (a.y + b.y) / 2};
    };
    const bool first_on = on(0);
    const Point initial = first_on ? point(0) : on(size - 1) ? point(size - 1) : middle(point(size - 1), point(0));
    Point current = initial;
    std::size_t pending = size;
    Contour segments;
    for (std::size_t i = first_on ? 1 : 0; i < size; ++i) {
        const auto &p = point(i);
        if (on(i)) {
            if (pending != size)
                segments.push_back({current, point(pending), p});
            else if (keep_zero_lines || current != p)
                segments.push_back({current, p});
            current = p;
            pending = size;
        } else {
            if (pending != size) {
                auto implied = middle(point(pending), p);
                segments.push_back({current, point(pending), implied});
                current = std::move(implied);
            }
            pending = i;
        }
    }
    if (pending != size)
        segments.push_back({current, point(pending), initial});
    else if (current != initial || (keep_zero_lines && first_on && size > 1))
        segments.push_back({current, initial});
    return segments;
}

} // namespace glyphometry::detail
