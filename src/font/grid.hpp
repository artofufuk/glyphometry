#pragma once

#include <glyphometry/geometry.hpp>

namespace glyphometry::sfnt {

// Round ties toward positive infinity, including negative half steps.
// Integer division truncates toward zero, so signed remainders need
// different strictness on the two sides of a tie.
inline Rational on_grid(const Rational &value, unsigned scale) {
    const auto divisor = denominator(value);
    const boost::multiprecision::cpp_int scaled = numerator(value) * scale;
    boost::multiprecision::cpp_int whole = scaled / divisor;
    const boost::multiprecision::cpp_int twice = 2 * (scaled % divisor);
    if (twice >= divisor)
        ++whole;
    else if (twice < -divisor)
        --whole;
    return {whole, scale};
}

} // namespace glyphometry::sfnt
