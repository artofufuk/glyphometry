#pragma once

// Exact real root isolation for the low degree polynomials of outline
// geometry. Polynomials are in the power basis, constant term first, with
// rational coefficients.

#include <glyphometry/geometry.hpp>

#include <array>
#include <vector>

namespace glyphometry::detail {

using Polynomial = std::vector<Rational>;

void trim(Polynomial &p);
Rational evaluate(const Polynomial &p, const Rational &t);
Polynomial derivative(const Polynomial &p);

// Power coefficients of a Bezier coordinate from its controls.
Polynomial from_bezier(const std::vector<Rational> &controls);

struct RootSet {
    std::vector<Rational> exact;                     // roots found exactly
    std::vector<std::array<Rational, 2>> enclosed;   // open intervals, one root each
};

// The distinct real roots of p in the closed interval [0,1]. Each enclosed
// interval holds exactly one root and has width at most tolerance; its ends
// are not roots. The zero polynomial has no isolated roots and gives none.
RootSet roots01(Polynomial p, const Rational &tolerance);

} // namespace glyphometry::detail
