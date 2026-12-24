#pragma once

// Exact real root isolation for the low degree polynomials of outline
// geometry. Polynomials are in the power basis, constant term first, with
// rational coefficients.

#include <glyphometry/geometry.hpp>

#include <array>
#include <utility>
#include <vector>

namespace glyphometry::detail {

using Polynomial = std::vector<Rational>;

void trim(Polynomial &p);
Rational evaluate(const Polynomial &p, const Rational &t);
Polynomial derivative(const Polynomial &p);
// Quotient and remainder. The divisor must be nonzero and trimmed.
std::pair<Polynomial, Polynomial> divide_polynomials(Polynomial a, const Polynomial &b);
// Power coefficients of p(lo + (hi - lo) s).
Polynomial restrict_polynomial(const Polynomial &p, const Rational &lo, const Rational &hi);

Polynomial add(Polynomial a, const Polynomial &b);
Polynomial subtract(Polynomial a, const Polynomial &b);
Polynomial multiply(const Polynomial &a, const Polynomial &b);
bool is_zero(const Polynomial &p);
Polynomial gcd(Polynomial a, Polynomial b);

// Sum of signed jumps through infinity of numerator / denominator in (0,1).
// A jump from negative to positive infinity contributes +1.
int cauchy_index(Polynomial numerator, Polynomial denominator);

// Power coefficients of a Bezier coordinate from its controls.
Polynomial from_bezier(const std::vector<Rational> &controls);

// Bernstein coefficients of p on [0,1].
std::vector<Rational> bernstein(const Polynomial &p);

// True iff p(t) > 0 for every real t in [0,1].
bool positive_on_01(Polynomial p);

struct RootSet {
    std::vector<Rational> exact;                     // roots found exactly
    std::vector<std::array<Rational, 2>> enclosed;   // open intervals, one root each
};

// The distinct real roots of p in the closed interval [0,1]. Each enclosed
// interval holds exactly one root and has width at most tolerance; its ends
// are not roots. The zero polynomial has no isolated roots and gives none.
RootSet roots01(Polynomial p, const Rational &tolerance);

// The sign of p just after t when after is true, otherwise just before.
int sign_beside(Polynomial p, const Rational &t, bool after);

} // namespace glyphometry::detail
