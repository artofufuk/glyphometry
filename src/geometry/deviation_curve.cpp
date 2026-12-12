#include "deviation_curve.hpp"
#include "polynomial.hpp"

#include <algorithm>
#include <stdexcept>

namespace glyphometry::detail {
namespace {

using Relation = DeviationRelation;

Relation compare(const Rational &x, const Rational &limit) {
    return x > limit ? Relation::above : x < limit ? Relation::below : Relation::equal;
}

CurveDeviation observed(const Rational &value, const Rational &t, const Rational &limit) {
    return {{value, value}, {t, t}, compare(value, limit)};
}

Rational norm2(const Point &p) { return p.x * p.x + p.y * p.y; }

// For Q a quadratic and U the largest squared control length, the
// Bernstein hulls give |Q| <= sqrt(U), |Q'| <= 4 sqrt(U) and
// |Q''| <= 8 sqrt(U). Therefore |(|Q|^2)''| <= 48 U. A stationary
// value in a bracket of width w differs from the midpoint value by
// at most 6 U w^2. Choose w so the full interval fits 2^(-bits).
Rational root_width(const Rational &upper, unsigned bits) {
    using boost::multiprecision::cpp_int;
    const Rational scale = 12 * upper;
    const int top = static_cast<int>(boost::multiprecision::msb(numerator(scale)));
    const int bottom = static_cast<int>(boost::multiprecision::msb(denominator(scale)));
    const int exponent = std::max(0, top - bottom + 1 + static_cast<int>(bits));
    return {1, cpp_int(1) << ((exponent + 1) / 2)};
}

// An open isolating interval contains one distinct stationary point.
// The Cauchy index of S' (P-limit) / S is the sign there, even on
// equality or when the stationary point has multiplicity greater than one.
Relation critical_relation(const Polynomial &p, const Polynomial &s, const Rational &limit,
                           const Rational &lo, const Rational &hi) {
    auto margin = restrict_polynomial(p, lo, hi);
    margin.front() -= limit;
    const auto roots = restrict_polynomial(s, lo, hi);
    const int sign = cauchy_index(multiply(derivative(roots), margin), roots);
    return sign > 0 ? Relation::above : sign < 0 ? Relation::below : Relation::equal;
}

} // namespace

CurveDeviation curve_deviation(const Segment &difference, const Rational &threshold_squared,
                               unsigned bits, const ComparisonBudget &budget) {
    if (difference.size() != 2 && difference.size() != 3)
        throw std::invalid_argument("Expected a line or quadratic difference");
    const auto a = budget.bounded(norm2(difference.front()));
    const auto b = budget.bounded(norm2(difference.back()));
    auto best = a >= b ? observed(a, 0, threshold_squared) : observed(b, 1, threshold_squared);
    if (difference.size() == 2)
        return best;
    const auto upper = budget.bounded(norm2(difference[1]));
    if (upper <= best.squared.lower)
        return best;

    const auto coordinate = [&](Rational Point::*axis) {
        return from_bezier({difference[0].*axis, difference[1].*axis, difference[2].*axis});
    };
    const auto x = coordinate(&Point::x), y = coordinate(&Point::y);
    const auto p = add(multiply(x, x), multiply(y, y));
    const auto s = derivative(p);
    const auto critical = roots01(s, root_width(upper, bits));
    for (const auto &t : critical.exact) {
        const auto value = budget.bounded(evaluate(p, t));
        if (value > best.squared.lower)
            best = observed(value, t, threshold_squared);
    }
    for (const auto &[lo, hi] : critical.enclosed) {
        const auto value = budget.bounded(evaluate(p, (lo + hi) / 2));
        const Rational radius = 6 * upper * (hi - lo) * (hi - lo);
        const Rational low = value - radius, high = value + radius;
        MeasureInterval bounds{std::max(Rational(0), low), std::min(upper, high)};
        if (bounds.upper <= best.squared.lower)
            continue;
        Relation relation;
        if (bounds.lower > threshold_squared) {
            relation = Relation::above;
        } else if (bounds.upper < threshold_squared) {
            relation = Relation::below;
        } else {
            relation = critical_relation(p, s, threshold_squared, lo, hi);
            if (relation != Relation::below)
                bounds.lower = threshold_squared;
            if (relation != Relation::above)
                bounds.upper = threshold_squared;
        }
        if (bounds.lower > best.squared.lower || relation > best.relation ||
            (bounds.lower == best.squared.lower && bounds.upper > best.squared.upper)) {
            best.squared.lower = bounds.lower;
            best.parameter = {lo, hi};
        }
        best.relation = std::max(best.relation, relation);
        best.squared.upper = std::max(best.squared.upper, bounds.upper);
    }
    return best;
}

} // namespace glyphometry::detail
