#include <glyphometry/sweep.hpp>

#include <stdexcept>

namespace glyphometry {

SweepDecision SweepCertificate::compare(const Rational &clearance) const {
    if (clearance < 0)
        throw std::invalid_argument("Negative clearance");
    const Rational threshold = clearance * clearance;
    if (distance2.lower > threshold)
        return SweepDecision::clear;
    if (distance2.upper <= threshold)
        return SweepDecision::within;
    return SweepDecision::undecided;
}

MeasureInterval SweepCertificate::distance(unsigned fractional_bits) const {
    using boost::multiprecision::cpp_int;
    if (fractional_bits > 4096 || distance2.lower < 0 || distance2.upper < distance2.lower)
        throw std::invalid_argument("Invalid distance or precision");
    const cpp_int scale = cpp_int{1} << fractional_bits;
    auto root = [&](const Rational &value, bool up) {
        const cpp_int n = numerator(value) << (2 * fractional_bits);
        const cpp_int d = denominator(value);
        const cpp_int quotient = n / d;
        cpp_int k = sqrt(quotient);
        if (up && k * k * d < n)
            ++k;
        return Rational(k, scale);
    };
    return {root(distance2.lower, false), root(distance2.upper, true)};
}

} // namespace glyphometry
