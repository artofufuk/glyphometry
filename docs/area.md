# signed area on two design axes

A contour can shrink and recover as weight and width change. The
smallest signed area can occur between masters. Even an isolated zero
can lie at an irrational axis position. An area model answers these
questions over a complete bilinear cell using rational arithmetic.

## use from c++

```cpp
#include <glyphometry/area_verifier.hpp>
#include <stdexcept>

glyphometry::AreaLevel check_contour(glyphometry::AreaCell cell,
                                     std::size_t index) {
    const auto result = glyphometry::area_model(cell);
    if (!result.model)
        throw std::runtime_error("area model unavailable");
    const auto &model = *result.model;
    const auto check = glyphometry::verification::verify_area_model(cell, model);
    if (!check.accepted)
        throw std::runtime_error(check.reason);
    return model.contours.at(index).locate(0, 32);
}
```

Call with `check_contour({p00, p10, p01, p11}, 0)`. The first index
varies along u and the second along v. Both axes run from 0 to 1.
The four outlines must share units, frame, contour order, segment
degrees and corresponding controls. The library checks structure.
The caller chooses the point correspondence.

Link `glyphometry::glyphometry` and `glyphometry::verifier` for this
example. Applications that only construct and query the model can
include `glyphometry/area.hpp` and link the core alone.

## result contract

Each contour has its own surface. `model.total` adds their signed
areas. Clockwise travel contributes negative area. Holes, overlapping
contours and retraced paths count with winding multiplicity. Opposite
orientations can cancel in the sum. Use [ink comparison](ink.md) for
the area of a nonzero fill. A sign change detects a reversal of net
signed area. A constant sign alone cannot establish simplicity.

- `at(u, v)` returns the exact area in squared design units.
- `classify(level)` returns `above` or `below` for strict separation,
  `touches_from_above` for a minimum equal to the level,
  `touches_from_below` for a maximum equal to it, `equal` for a
  constant surface at the level and `crosses` when both sides occur.
- `locate(level, bits)` retains that decision and encloses one solution
  if the level is attained. Each closed interval has width 2^(-bits).
  It bisects u then v, preferring the lower half on ties. Other
  solutions may lie outside the returned box.
- `extrema(bits)` encloses the global minimum and maximum separately.
  Each interval has width at most the coefficient span times 2^(-bits).
  Extrema attained on the boundary are returned exactly.

Queries default to level zero and 24 bits. Coordinates outside the
unit square and refinements above 64 bits throw `std::invalid_argument`.
The level decision is independent of the refinement setting.
Construction accepts `ComparisonLimits` and a stop token. A stopped
construction returns a reason and no model. Storage is nine rational
coefficients per contour plus nine for the sum. Query cost is independent
of the number of segments, and depends on coefficient size and refinement.

The C11 functions `gm_area_level` and `gm_area_extrema` take the same
four outlines. Pass a contour index or `SIZE_MAX` for the sum. The
level is the exact value of the supplied finite double. Output intervals
round outward. Check `attained` before reading a location. On error
both functions return zero and preserve the destination.

## a measured example

Consider contour 0 of the Roboto capital theta, U+0398. In the
[four-snapshot experiment](../VALIDATION.md#roboto), the corner areas
range from -81585 to -57239. On the full-width edge v = 1, the exact
area is

    A(u, 1) = 21708 u² - 25377 u - 77916

The minimum is -823288249/9648 at u = 8459/14472. Its magnitude exceeds
the largest corner magnitude by 4.59 percent. The surface crosses
-85000 although every corner is above that threshold. The regression
test includes all nine coefficients and runs offline.

The computation concerns the supplied snapshots. To use it on a
variable font, split the design space where scalar functions change
slope and supply compatible corners in normalized coordinates. Axis
mapping, variation table decoding, hinting and rounding belong to the
caller. The experiment uses unhinted FreeType snapshots and interpolates
their returned coordinates. It makes no claim about intermediate
rasterizer rounding or hidden variation regions.

## construction and verification

Green's formula gives area as half the integral of x dy - y dx.
For a degree n Bézier curve with controls P_i, the coefficient of
cross(P_i, P_j), i < j, is

    (j-i) C(n,i) C(n,j) Beta(i+j, 2n-i-j) / 2

For degrees one to three a common denominator of 60 suffices. Each
control is bilinear in the two axes. Multiplying their Bernstein bases
gives a degree (2,2) tensor polynomial for each contour. The static
signed area and single-axis hazard queries use the same integral weights.

The separate verifier reconstructs the four-corner blend at each pair
from {0, 1/2, 1}. It integrates x dy on the closed path using Boole's
five-point rule. The integrand has degree at most five, so the rule is
exact. Agreement at all nine nodes proves polynomial identity by
univariate interpolation in each axis in turn. The verifier checks
the surfaces and total. Level classification has a separate differential
test against integer subdivision and factored squares.

## level decision

Subtract the level from every coefficient. For fixed u the result is

    F(u,v) = P(u)(1-v)² + 2 Q(u)v(1-v) + R(u)v²

First check all four quadratic edges. When the edges are nonnegative,
a negative value requires Q < 0 and D = PR - Q² < 0. On each connected
interval where Q < 0, D is nonnegative at its endpoints. At a zero of
Q this follows from P,R >= 0. At the cell boundary it follows from
the edge check. A negative minimum of D must then occur at an interior
stationary point. If there is no negative value, an interior zero with
Q < 0 is stationary as well. Constant D is handled directly.

D has degree at most four. At the distinct roots of S = D' in (0,1),
the Sturm-Tarski query for a polynomial H sums sign(H) by computing
the Cauchy index of S'H/S. The weight sign(Q)² - sign(Q) selects
exactly the roots with Q < 0. Weighted queries for 1, D and D² give
the count, signed balance and nonzero count, each doubled. This detects
tangency and repeated roots without floating-point tolerances. Applying
the same minimum test to -F determines the maximum sign. Continuity
then decides whether the level is attained.

## references

- [OpenType Font Variations overview](https://learn.microsoft.com/en-us/typography/opentype/spec/otvaroverview), interpolation scalars and normalized coordinates.
- Jacob, Blu and Unser, [An Exact Method for Computing the Area Moments of Wavelet and Spline Curves](https://mil.ee.ntu.edu.tw/pdfs/jacob0102.pdf), 2001.
- Li, [The Sturm-Tarski Theorem](https://isa-afp.org/browser_info/current/AFP/Sturm_Tarski/outline.pdf).
- Narkawicz, Muñoz and Dutle, [A Decision Procedure for Univariate Polynomial Systems Based on Root Counting and Interval Subdivision](https://doi.org/10.6092/issn.1972-5787/8212), 2018.
