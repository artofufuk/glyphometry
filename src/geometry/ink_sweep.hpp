#pragma once

#include "comparison_limits.hpp"
#include <glyphometry/ink.hpp>

namespace glyphometry::ink {

struct Winding {
    int a{}, b{}, clip{};
    friend bool operator==(const Winding &, const Winding &) = default;

    void add(const Winding &other, int sign) {
        a += sign * other.a;
        b += sign * other.b;
        clip += sign * other.clip;
    }
};

struct Edge {
    Point a, b;
    Winding count;
};

// Index zero is the unbounded exterior. The rest are left only, right
// only and common ink, in that order.
using Partition = std::array<Rational, 4>;

inline unsigned face(const Winding &w, bool clipped) {
    if (clipped && !w.clip)
        return 0;
    return (w.a != 0 ? 1U : 0U) | (w.b != 0 ? 2U : 0U);
}

Partition sweep(const std::vector<Edge> &edges, bool clipped, const detail::ComparisonBudget &budget);

} // namespace glyphometry::ink
