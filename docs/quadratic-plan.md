# shared quadratic conversion

A cubic can be exactly quadratic in one master and require several
pieces in another. Converting the masters separately can change their
point correspondence. A quadratic plan chooses a single partition per
source segment, keeps the same degree and segment order across masters
and reports the maximum squared error on each partition.

## example

The two arches share their endpoints. The second handle rises by 12
units in the second master. At a quarter unit of tolerance the first
arch alone would need one quadratic. The shared conversion uses two
quadratics and one closing line in each master.

```cpp
#include <glyphometry/quadratic_plan.hpp>
#include <array>
#include <iostream>

int main() {
    using namespace glyphometry;
    Outline light;
    light.contours = {{{{0, 0}, {8, 16}, {16, 16}, {24, 0}},
                       {{24, 0}, {0, 0}}}};
    auto bold = light;
    bold.contours[0][0][2].y = 28;
    const std::array masters{light, bold};

    const auto result = quadratic_plan(masters, Rational(1, 4));
    if (!result.plan)
        return 1;
    const auto &arch = result.plan->ranges.front();
    std::cout << arch.count << ' ' << arch.master << ' ' << arch.error2 << '\n';

    const auto limited = quadratic_plan_for_budget(masters, 3);
    if (!limited.plan)
        return 1;
    return limited.plan->masters[1].contours == result.plan->masters[1].contours ? 0 : 1;
}
```

The program prints `2 1 3/64`. Each `QuadraticRange` identifies a
source contour and segment, the output index `first` within that
contour and the number of pieces `count`. Piece j covers the original
parameter interval from j/count to (j+1)/count. Indices start at zero.
The first master attaining the error breaks ties.

## guarantees

Supply one or more closed outlines with the same positive units per em,
nonempty frame, contour order, segment order and segment degrees. Establish
point correspondence first, for example with `match_masters`. Lines and
quadratics pass through unchanged. Each cubic piece keeps its endpoints
and midpoint. The error measures Euclidean distance at corresponding
parameters in design units, before rounding. It bounds Hausdorff distance.
Check tangent continuity and fill topology separately.

The partition works for every convex blend of the input controls,
including a bilinear cell with four corner masters. The construction
commutes with interpolation on that partition. A blend with negative
coefficients, independent hinting and integer rounding each need a
separate check. Use [`truetype_plan`](truetype-plan.md) with the originals and the plan to
test a shared pattern of stored and implied points on the integer grid.

## error and optimality

For cubic controls P0 through P3, write D = P3 - 3P2 + 3P1 - P0.
On a source interval of length h, the third difference is h³D.
The cubic minus its quadratic interpolant has three zeros and leading
coefficient h³D. In the local parameter t the residual is therefore

```text
R(t) = h³ D t (1 - t) (1 - 2t) / 2.
```

At t = (3 ± √3)/6 the residuals are opposite vectors of maximum
squared norm h⁶ |D|² / 432. Changing the quadratic control by a vector
v while keeping the endpoints subtracts the same v/3 at both points.
The mean of the two squared norms increases by |v|²/9. At least one
is as large as that mean. This proves optimality for a quadratic that
interpolates the two given endpoints.

Among n pieces at least one has length at least 1/n. Equal lengths
attain that lower bound simultaneously on every master. Since D is
linear in the controls, the triangle inequality bounds the norm of
every convex blend by the largest master norm. The limiting master
attains the bound. The exact shared squared error for source segment i is

```text
E_i(n) = max_m |D_im|² / (432 n⁶).
```

`quadratic_plan` uses integer search for the least n meeting a positive
tolerance on each cubic. `quadratic_plan_for_budget` starts with one
piece per source segment and splits the current worst segments together.
To lower the maximum, every segment tied at that value needs at least
one more piece. If they all fit, each increment is necessary. Otherwise
the current error is optimal and the remaining space can stay unused.
This also minimizes the total piece count among solutions attaining
the optimum. Both results assume fixed source segment boundaries and
an affine reparameterization of each piece.

The budget counts output segments per master, including unchanged lines
and quadratics. Independently, `ComparisonLimits::max_certificate_pieces`
bounds the sum across masters. A stop returns a reason and no partial
plan. Nonpositive tolerance throws `std::invalid_argument`. The unit
test checks 875 allocations by exhaustive search and places a pair of
rational tolerances on opposite sides of √3.

For background on endpoint constraints see Bogacki, Weinstein and Xu,
[Degree reduction of Bézier curves by uniform approximation with endpoint
interpolation](https://doi.org/10.1016/0010-4485(94)00011-2). The
[fontTools cu2qu documentation](https://fonttools.readthedocs.io/en/stable/cu2qu/)
covers quadratic spline conversion in a font production workflow.
