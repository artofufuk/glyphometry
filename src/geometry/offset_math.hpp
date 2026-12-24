#pragma once

#include "polynomial.hpp"
#include "segment_math.hpp"

#include <algorithm>
#include <vector>

// Rounding and tangents shared by curve and outline offsets. Everything that
// is approximate here only proposes a curve; the callers certify the result.

namespace glyphometry::detail {

inline Point scaled(const Point &p, const Rational &s) { return {p.x * s, p.y * s}; }
inline Point left_normal(const Point &p) { return {-p.y, p.x}; }

// The dyadic grid that offset points are rounded to.
class OffsetGrid {
    using Integer = boost::multiprecision::cpp_int;

  public:
    // Fine enough to keep rounding small beside the tolerance and the distance.
    OffsetGrid(const Rational &tolerance, const Rational &distance) {
        const Rational target = std::min<Rational>(tolerance, absolute(distance) / 2) / 64;
        unsigned bits = 20;
        while (bits < 44 && Rational(1, Integer(1) << bits) > target)
            ++bits;
        scale_ = Integer(1) << bits;
    }

    Point round(const Point &p) const { return {round(p.x), round(p.y)}; }

    // The grid point nearest to p moved by distance along the left normal of
    // tangent, which needs no unit length.
    Point offset(const Point &p, const Point &tangent, const Rational &distance) const {
        const Rational length2 = norm2(tangent);
        return {offset(p.x, -distance * tangent.y, length2), offset(p.y, distance * tangent.x, length2)};
    }

  private:
    Integer scale_;

    static Integer nearest_integer(const Rational &v) {
        const Integer n = numerator(v), d = denominator(v);
        return n >= 0 ? Integer((2 * n + d) / (2 * d)) : Integer(-((d - 2 * n) / (2 * d)));
    }
    Rational round(const Rational &v) const { return {nearest_integer(v * scale_), scale_}; }

    // Rounds base + step / sqrt(length2) by comparing squares.
    Rational offset(const Rational &base, const Rational &step, const Rational &length2) const {
        if (step == 0)
            return round(base);
        const Rational start = base * scale_;
        const Rational move2 = Rational(scale_ * scale_) * step * step / length2;
        const int direction = step > 0 ? 1 : -1;
        const Integer shift = Integer(1) << 64;
        const Integer root = boost::multiprecision::sqrt(numerator(move2) * shift * shift / denominator(move2));
        Integer n = nearest_integer(start + direction * Rational(root, shift));
        const auto reaches = [&](const Rational &limit) {
            const Rational gap = limit - start;
            return direction > 0 ? gap <= 0 || move2 >= gap * gap : gap <= 0 && move2 <= gap * gap;
        };
        const Rational half(1, 2);
        while (reaches(n + half))
            ++n;
        while (!reaches(n - half))
            --n;
        return {n, scale_};
    }
};

// 1 / sqrt(v) with a relative error near 2^-64.
inline Rational inverse_sqrt(const Rational &v) {
    using boost::multiprecision::cpp_int;
    const cpp_int a = numerator(v), b = denominator(v);
    const unsigned bits_a = msb(a), bits_b = msb(b);
    const cpp_int shift = cpp_int(1) << (64 + (bits_a > bits_b ? (bits_a - bits_b) / 2 + 1 : 0));
    return {boost::multiprecision::sqrt(b * shift * shift / a), shift};
}
inline Point unit(const Point &v) { return scaled(v, inverse_sqrt(norm2(v))); }

// The derivative without the factors t and 1 - t that both coordinates share,
// so that it points along the curve at both ends.
struct Hodograph {
    Polynomial x, y;

    explicit Hodograph(const Segment &s);
    Point at(const Rational &t) const { return {evaluate(x, t), evaluate(y, t)}; }
};

// Sorted interior parameters at which a segment is divided before it is
// offset: cusps and other points without a derivative and, with turns,
// inflections and extrema.
std::vector<Rational> offset_cuts(const Segment &s, bool turns);

} // namespace glyphometry::detail
