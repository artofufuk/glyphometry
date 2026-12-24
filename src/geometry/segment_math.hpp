#pragma once

#include "rational_math.hpp"

#include <glyphometry/glyph_math.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>
#include <vector>

// Exact helpers for points and Bezier segments inside the geometry library.

namespace glyphometry::detail {

inline Point plus(const Point &a, const Point &b) { return {a.x + b.x, a.y + b.y}; }
inline Point minus(const Point &a, const Point &b) { return {a.x - b.x, a.y - b.y}; }
inline Point midpoint(const Point &a, const Point &b) { return {(a.x + b.x) / 2, (a.y + b.y) / 2}; }
inline Rational cross(const Point &a, const Point &b) { return a.x * b.y - a.y * b.x; }
inline Rational dot(const Point &a, const Point &b) { return a.x * b.x + a.y * b.y; }
inline Rational norm2(const Point &a) { return dot(a, a); }
inline bool is_zero(const Point &a) { return a.x == 0 && a.y == 0; }

inline void require_segment(const Segment &s) {
    if (s.size() < 2 || s.size() > 4)
        throw std::invalid_argument("Expected a line, quadratic or cubic segment");
}

// The x or y values of the controls.
inline std::vector<Rational> coordinates(const Segment &s, Rational Point::*axis) {
    std::vector<Rational> c;
    c.reserve(s.size());
    for (const auto &p : s)
        c.push_back(p.*axis);
    return c;
}

// The first direction in which a segment leaves its start, and the last in
// which it arrives at its end. Zero when all controls are one point.
inline Point start_direction(const Segment &s) {
    for (std::size_t k = 1; k < s.size(); ++k)
        if (s[k] != s.front())
            return minus(s[k], s.front());
    return {};
}
inline Point end_direction(const Segment &s) {
    for (std::size_t k = s.size() - 1; k-- > 0;)
        if (s[k] != s.back())
            return minus(s.back(), s[k]);
    return {};
}

// Whether two joined lines run in the same direction.
inline bool continues_line(const Segment &a, const Segment &b) {
    if (a.size() != 2 || b.size() != 2)
        return false;
    const Point u = minus(a[1], a[0]), v = minus(b[1], b[0]);
    return cross(u, v) == 0 && dot(u, v) > 0;
}

// Splits a segment at increasing parameters inside (0,1).
inline std::vector<Segment> split_at(const Segment &s, const std::vector<Rational> &parameters) {
    std::vector<Segment> pieces;
    pieces.reserve(parameters.size() + 1);
    Segment rest = s;
    Rational done = 0;
    for (const auto &t : parameters) {
        auto [left, right] = split(rest, (t - done) / (1 - done));
        pieces.push_back(std::move(left));
        rest = std::move(right);
        done = t;
    }
    pieces.push_back(std::move(rest));
    return pieces;
}

struct ChordPoint {
    Rational distance2; // from the query
    Rational t;         // along the chord, in [0,1]
    Point point;
};

inline ChordPoint closest_on_chord(const Point &query, const Point &a, const Point &b) {
    const Point d = minus(b, a);
    const Rational length2 = norm2(d);
    Rational t = length2 == 0 ? Rational(0) : Rational(dot(minus(query, a), d) / length2);
    t = std::clamp(t, Rational(0), Rational(1));
    const Point p{a.x + d.x * t, a.y + d.y * t};
    return {norm2(minus(query, p)), t, p};
}

// A closed box, here always around the controls and so around the curve.
struct Box {
    Rational xmin, ymin, xmax, ymax;
};

inline Box control_box(const Segment &s) {
    Box b{s.front().x, s.front().y, s.front().x, s.front().y};
    for (std::size_t i = 1; i < s.size(); ++i) {
        b.xmin = std::min(b.xmin, s[i].x);
        b.ymin = std::min(b.ymin, s[i].y);
        b.xmax = std::max(b.xmax, s[i].x);
        b.ymax = std::max(b.ymax, s[i].y);
    }
    return b;
}

inline bool boxes_meet(const Box &a, const Box &b) {
    return a.xmin <= b.xmax && b.xmin <= a.xmax && a.ymin <= b.ymax && b.ymin <= a.ymax;
}

} // namespace glyphometry::detail
