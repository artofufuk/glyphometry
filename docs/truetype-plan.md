# rounding a shared outline

An on-curve point between two TrueType handles can be left out. The
reader then inserts their midpoint. Moving one node this way changes
both of its incident curves. Testing each removal on its own can give
a set that fails when applied together. A decision that works in one
master can also fail in another.

## example

The first master is a loop made of four arcs. Its four handles suffice
to reconstruct all four nodes. The second master moves the closing node
one unit to the left. At zero tolerance both masters must store this
node to keep the same point indices. At one unit they can omit it.

```cpp
#include <glyphometry/truetype_plan.hpp>
#include <array>
#include <iostream>

int main() {
    using namespace glyphometry;
    Outline a;
    a.contours = {{{{0, 1}, {0, 0}, {1, 0}},
                   {{1, 0}, {2, 0}, {2, 1}},
                   {{2, 1}, {2, 2}, {1, 2}},
                   {{1, 2}, {0, 2}, {0, 1}}}};
    auto b = a;
    auto &loop = b.contours.front();
    loop.front().front() = loop.back().back() = {-1, 1};
    const std::array originals{a, b};
    const auto curves = quadratic_plan(originals, Rational(1, 4));
    if (!curves.plan)
        return 1;

    for (int tolerance : {0, 1}) {
        const auto result = truetype_plan(originals, *curves.plan, tolerance);
        if (result.infeasible_contour)
            return 2;
        if (!result.plan)
            return 3;
        const auto &p = *result.plan;
        std::cout << p.stored_points << ' ' << p.implied_points << '\n';
        if (!tolerance && from_truetype_points(p.masters[1][0]) != loop)
            return 4;
    }
}
```

The output is `5 3` followed by `4 4`. Counts are per master.
`masters[m][c]` is a list of stored points in contour order. Adjacent
off-curve controls imply an on-curve midpoint, including across the
closing edge. A contour can contain only off-curve controls.

## choosing the grid points

Start with a [quadratic plan](quadratic-plan.md). Round each coordinate
of each node and handle to the nearest integer, with half ties toward
positive infinity. A node between two quadratic pieces has a second
option, the exact midpoint of the rounded handles. This option costs
zero stored points. All handles are mandatory. Line endpoints must be
stored.

For each piece, test the possible choices at its two ends. Keep a pair
only if it works in every master. For each possible initial state, track
the cheapest prefix ending in each of the two states. Include the last
edge back to the chosen initial state. Once the end state is known,
earlier choices have no effect on the cost of the remaining edges. This
gives the fewest stored points on this partition under this rounding
rule. A contour of n pieces and m masters needs at most 4mn geometric
checks and two linear passes for the two starting states. Rational
arithmetic costs depend on the input bit lengths.

## continuous error check

A piece with index j in a range of length k corresponds to the original
curve at (j + t)/k for local t between 0 and 1. Write D(t) for the
difference between this curve and the decoded rounded piece. The test is

```text
f(t) = tolerance² - D(t) · D(t) ≥ 0  for every t in [0, 1].
```

The planner recomputes D from the originals, even if the supplied plan
reports zero error. D has degree at most three. A control polygon inside
the allowed disk suffices by convexity. In the remaining cases, check
the endpoints, reject a negative midpoint and try the degree-six
Bernstein bound on f. If the sign remains undecided, every negative
minimum in the open interval must occur at a root of s = f′. The
Sturm–Tarski query for a polynomial g is the sum of sign(g) at the
distinct interior roots of s. It equals the Cauchy index of s′g/s
with inward limits at the endpoints. Subtracting the query for f from
the query for f² counts each negative stationary value twice, even at
a repeated root of s. A contact with f = 0 contributes zero. This
decides equality using rational arithmetic without a sampling step.

## limits

- `infeasible_contour` gives the first zero-based contour without a
  common solution under the chosen rounding rules. Other interruptions
  have a `stop_reason`. Neither case returns a partial plan. Zero
  tolerance is valid. A negative value throws `std::invalid_argument`.
- All input and candidate contours must correspond. Both are checked
  against the supplied `ComparisonLimits`. Passing the tolerance on
  the unrounded curves alone does not guarantee success on the grid.
- A common pattern makes midpoint insertion linear. For any common
  nonnegative blend weights summing to one, the error vector is the
  same blend of the master errors. Its norm stays within tolerance.
  This covers real interpolation of the returned points before any
  further rounding. It does not cover extrapolation, arbitrary
  [gvar](https://learn.microsoft.com/en-us/typography/opentype/spec/gvar)
  deltas, instructions or rasterization.
- Distance alone does not preserve winding, counters, smoothness or
  component attachment indices. Recheck these when editing a font.
  The output is geometry. A writer must validate
  [glyf](https://learn.microsoft.com/en-us/typography/opentype/spec/glyf)
  field widths, deltas and point references before encoding.

See the [independent replay](../VALIDATION.md#rounding-outlines) on
three static CFF fonts and a TrueType font.
