#pragma once

#include <glyphometry/geometry.hpp>
#include <stdexcept>

namespace glyphometry::detail {

// For i < j the coefficient of cross(P_i, P_j) in the signed area is
// (j-i)/2 * C(n,i) C(n,j) * Beta(i+j, 2n-i-j). Clear denominators
// once per contour. The six entries in each row follow lexicographic order.
inline constexpr unsigned area_scale = 60;
inline constexpr unsigned area_weights[3][6] = {{30}, {20, 10, 20}, {18, 9, 3, 9, 9, 18}};

inline Rational area_cross(const Point &a, const Point &b) {
    return a.x * b.y - a.y * b.x;
}

template <class F> void for_area_pairs(const Contour &contour, F &&term) {
    if (contour.empty())
        return;
    const Point *previous = nullptr;
    for (std::size_t s = 0; s < contour.size(); ++s) {
        const auto &segment = contour[s];
        const auto count = segment.size();
        if (count < 2 || count > 4)
            throw std::invalid_argument("Area requires line, quadratic or cubic segments");
        if (previous && *previous != segment.front())
            throw std::invalid_argument("Area requires connected segments");
        previous = &segment.back();
        std::size_t pair = 0;
        for (std::size_t i = 0; i + 1 < count; ++i)
            for (std::size_t j = i + 1; j < count; ++j)
                term(s, i, j, area_weights[count - 2][pair++]);
    }
    if (*previous != contour.front().front())
        throw std::invalid_argument("Area requires closed contours");
}

} // namespace glyphometry::detail
