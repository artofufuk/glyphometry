#pragma once
#include <array>
#include <cstdint>
namespace glyphometry::tyq {
using Curve = std::array<std::int16_t,4>;
struct Range { int minimum, maximum; };
// Exact attained extrema of the rounded cubic Bernstein polynomial on closed unit interval.
// Round to nearest with ties towards positive infinity everywhere.
Range rounded_range(const Curve &);
int evaluate(const Curve &, std::uint32_t numerator, std::uint32_t denominator);
}
