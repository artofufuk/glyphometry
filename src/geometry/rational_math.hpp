#pragma once

#include <glyphometry/geometry.hpp>

#include <optional>
#include <utility>

namespace glyphometry::detail {

inline int sign(const Rational &v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }
inline Rational absolute(const Rational &v) { return v < 0 ? -v : v; }

// The square root when it is rational.
inline std::optional<Rational> exact_sqrt(const Rational &v) {
    using boost::multiprecision::cpp_int;
    if (v < 0)
        return std::nullopt;
    const cpp_int p = numerator(v), q = denominator(v);
    const cpp_int root_p = boost::multiprecision::sqrt(p), root_q = boost::multiprecision::sqrt(q);
    if (root_p * root_p != p || root_q * root_q != q)
        return std::nullopt;
    return Rational(root_p, root_q);
}

// Rational bounds of sqrt(v) for v >= 0 that differ by less than 2^-bits, and
// not at all when they are exact.
inline std::pair<Rational, Rational> sqrt_bounds(const Rational &v, unsigned bits) {
    using boost::multiprecision::cpp_int;
    if (v == 0)
        return {0, 0};
    // sqrt(p/q) = sqrt(p q) / q, scaled by 2^bits.
    const cpp_int p = numerator(v), q = denominator(v), scale = cpp_int(1) << bits;
    const cpp_int square = p * q * scale * scale;
    const cpp_int root = boost::multiprecision::sqrt(square);
    const Rational lower(root, q * scale);
    if (root * root == square)
        return {lower, lower};
    return {lower, Rational(root + 1, q * scale)};
}

} // namespace glyphometry::detail
