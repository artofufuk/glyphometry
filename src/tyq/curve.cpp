#include "curve.hpp"

#include <boost/multiprecision/cpp_int.hpp>
#include <algorithm>
#include <stdexcept>

namespace glyphometry::tyq {
namespace {
// For int16 controls, |a| < 2^18, |b| < 2^19, |c| < 2^18 and delta < 2^39.
// In rounded(), both squared terms in sign() are below 2^124. With
// uint32 denominators the translated evaluation numerator is below 2^113.
using Integer = boost::multiprecision::checked_int128_t;

// Sign of x + y sqrt(delta). Compare squares only when signs disagree.
int sign(const Integer &x, const Integer &y, const Integer &delta) {
    if (!y || !delta)
        return x.sign();
    if (!x || x.sign() == y.sign())
        return y.sign();
    const Integer difference = x*x - y*y*delta;
    return x.sign() * difference.sign();
}

// Round an ordinate (x + y sqrt(delta)) / den within the control hull.
int rounded(Integer x, Integer y, const Integer &delta, Integer den) {
    if (den < 0) {
        den = -den;
        x = -x;
        y = -y;
    }
    int lo = -32768, hi = 32768;
    while (hi - lo > 1) {
        const int mid = lo + (hi - lo) / 2;
        if (sign(2*x - (2*mid - 1)*den, 2*y, delta) >= 0)
            lo = mid;
        else
            hi = mid;
    }
    return lo;
}
} // namespace

Range rounded_range(const Curve &p) {
    Range range{std::min(p[0], p[3]), std::max(p[0], p[3])};
    const auto include = [&](int n) {
        range.minimum = std::min(range.minimum, n);
        range.maximum = std::max(range.maximum, n);
    };
    // Convert to at^3 + bt^2 + ct + d. Only interior extrema can
    // extend the endpoint range, since rounding is monotone.
    const Integer a = -p[0] + 3*p[1] - 3*p[2] + p[3];
    const Integer b = 3*(p[0] - 2*p[1] + p[2]);
    const Integer c = 3*(p[1] - p[0]);
    const Integer d = p[0];
    if (!a) {
        if (b && Integer(-c).sign() == b.sign() && Integer(2*b + c).sign() == b.sign())
            include(rounded(4*b*d - c*c, 0, 0, 4*b));
        return range;
    }
    const Integer delta = b*b - 3*a*c;
    if (delta <= 0)
        return range;
    // At t = (-b +/- sqrt(delta))/(3a), substitution eliminates t.
    for (const int s : {-1, 1}) {
        if (sign(-b, s, delta) != a.sign() || sign(3*a+b, -s, delta) != a.sign())
            continue;
        include(rounded(2*b*b*b - 9*a*b*c + 27*a*a*d, -2*s*delta, delta, 27*a*a));
    }
    return range;
}

int evaluate(const Curve &p, std::uint32_t numerator, std::uint32_t denominator) {
    if (!denominator || numerator > denominator)
        throw std::invalid_argument("Curve parameter outside [0,1]");
    const Integer u = numerator, v = denominator - numerator;
    const Integer value = v*v*v*p[0] + 3*v*v*u*p[1] + 3*v*u*u*p[2] + u*u*u*p[3];
    const Integer den = Integer(denominator)*denominator*denominator;
    // Translate the signed control hull to [0, 65535] to use floor division.
    const Integer shifted = value + 32768*den;
    return ((2*shifted + den) / (2*den)).convert_to<int>() - 32768;
}
} // namespace glyphometry::tyq
