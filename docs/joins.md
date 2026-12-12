# joins across two design axes

Two masters can draw the same curve yet produce a corner in between.
Split the cubic arch below at one third in the first master and two
thirds in the second. The split does not change either source curve.
It changes which controls move together.

## example

```cpp
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/joins.hpp>
#include <iostream>

int main() {
    using namespace glyphometry;
    const Segment arch{{0, 0}, {0, 3}, {3, 3}, {3, 0}};
    const auto master = [&](Rational t) {
        const auto [left, right] = split(arch, t);
        Outline shape;
        shape.contours = {{left, right, {arch.back(), arch.front()}}};
        return shape;
    };
    const auto a = master(Rational(1, 3));
    const auto b = master(Rational(2, 3));
    const auto result = audit_joins({a, b, a, b});
    if (!result.audit) return 2;
    for (const auto &f : result.audit->findings)
        std::cout << f.contour << ' ' << f.segment << '\n';
}
```

Link `glyphometry::glyphometry`. Repeating the two masters along v
checks a single axis. The program prints `0 1`, the start of the second
segment on contour zero. The two corners at the base are excluded.
With `z = u(1-u)`, the absolute tangent of the turn at the split is
`72z / (50 - 65z)`. It reaches `8/15` at u = 1/2. Giving both masters
the same split parameter restores the common tangent in this example.

## using the result

Pass four corresponding outlines in order `p00, p10, p01, p11`. The
first index varies along u, the second along v. Coordinates interpolate
bilinearly over the closed unit square. Outlines must share a positive
units per em, a coordinate frame, contour order, segment degrees and
point correspondence. The caller chooses the correspondence.

`JoinOptions::max_tangent` is the tangent of the largest allowed
unsigned turn. Zero requires regular G1 continuity. A value of `1/100`
allows about 0.573 degrees. Equality passes. Choose this threshold for
the design and the precision of its coordinates.

Every node belongs to one group, in order of precedence.

- `stationary_corners` counts nodes with a zero endpoint derivative at
  any master.
- `outside_corners` counts remaining nodes already beyond the limit
  at a master, including intended sharp corners.
- `within` counts eligible nodes meeting the limit throughout the cell.
- `findings` lists the remaining nodes in contour and segment order.

A finding identifies one failure per node. A vanished incoming or
outgoing derivative takes priority, in that order. A stationary
parameter can still have a limiting tangent. Otherwise `nonacute`
locates a right angle, even if the turn also exceeds 90 degrees
elsewhere. Only an acute `kink` carries a `peak_tangent` interval.
This encloses the largest absolute tangent over the entire cell.

`location` encloses at least one failure, which may lie on an edge.
Equal endpoints on both axes give an exact witness. The witness need
not maximize the angle. The `bits` parameter, from 0 through 64, sets
the maximum box width on each axis to 2^(-bits). For a finite peak
we bracket the value by doubling, then bisect the bracket up to
`bits` times. A proven equality can end refinement early. The failure
decision is independent of refinement.

Invalid options throw `std::invalid_argument`. If the inputs are
incompatible, a work limit is reached or the stop token fires,
`audit` is empty and `stop_reason` explains why. An audit with zero
eligible nodes says nothing about the excluded joins.

## calculation

At a node P let A = P - Pprev and B = Pnext - P, where Pprev and
Pnext are the adjacent Bézier controls. The derivatives have positive
degree factors that cancel in the angle test. For the dot product D,
determinant C and tangent limit k, the three conditions are

```text
D = A.x B.x + A.y B.y > 0
C = A.x B.y - A.y B.x
k D - C >= 0
k D + C >= 0
```

All three polynomials have degree at most two in each axis. The
implementation multiplies the bilinear Bernstein patches exactly and
uses the [biquadratic sign test](area.md) on the entire domain.
If D reaches zero, testing both squared lengths distinguishes
stationary derivatives from right angles. Otherwise the two margins
decide whether the peak exceeds k. No inverse trigonometric function
or sample grid enters the decision.

For an interior example take `x = 4(u+v)-2`, `y = 16uv` and the closed
polygon through `(0,0), (1,x+y), (0,50), (-1,-x)`. Its signed area is 50
everywhere. At the origin the tangent is `y / (1+x²+xy)`. The boundary
maximum is 2/11 and the center gives 4/13. Both pass k = 1/2. The
interior maximum is 1 at (1/4, 1/4). For fixed s = u+v the ratio
increases with uv, so it suffices to set u = v. There the denominator
minus the numerator is `(2s-1)²(4s+5)`.

## command line and c11

```sh
glyphometry joins U+20A9 narrow.ttf narrow-bold.ttf regular.ttf bold.ttf --tangent 1/100 --json --ci
glyphometry joins --paths p00.json p10.json p01.json p11.json --ci
```

Supply four static fonts with a common character or glyph name, or
four outline files. The JSON schema `glyphometry.joins/1` uses exact
rational strings for the input threshold and interval endpoints.
`--ci` returns 1 for new findings. A completed report otherwise returns
0. Invalid inputs or an incomplete audit return 2.

In C11 call `gm_audit_joins` with a summary, a null findings pointer
and zero capacity. Allocate `summary.findings` entries and repeat to
get details. The threshold uses the exact value of the supplied
binary64 number. Output intervals round outward. Errors leave both
outputs untouched. Only `GM_JOIN_KINK` has a defined angular peak.

## scope and sources

The test covers existing segment joins. It does not check curvature
continuity, crossings between segments, hinting or visibility in a
rasterizer. The supplied snapshots define one bilinear cell.
An OpenType variation model can have intermediate supports, mapped
axes and rounding. Split the domain where the interpolation rule
changes before applying the model. For variable TrueType outlines,
[`VariableGlyph::partition`](variable.md) gives these cuts in normalized
coordinates. Check each resulting cell separately. Exclusions at a
cell corner still apply at interior knots.
The [font inventory](../VALIDATION.md)
compares a model witness with a separate FreeType instance.

- Adobe, [Designing Multiple Master Typefaces](https://adobe-type-tools.github.io/font-tech-notes/pdfs/5091.Design_MM_Fonts.pdf#page=20),
  figure 2-8, describes tangent changes caused by point placement.
- Raph Levien, [From Spiral to Spline](https://levien.com/phd/thesis.pdf#page=171),
  chapter 10, figure 10.12, motivates the split-parameter regression.
- Barsky and DeRose, [geometric continuity](https://www2.eecs.berkeley.edu/Pubs/TechRpts/1984/Archive/CSD-84-205.pdf),
  distinguish tangent direction from parametric speed.
- Wenda Li, [The Sturm–Tarski Theorem](https://isa-afp.org/browser_info/current/AFP/Sturm_Tarski/outline.pdf),
  gives the sign-query identity used for interior critical points.
- The [OpenType variation overview](https://learn.microsoft.com/en-us/typography/opentype/spec/otvaroverview)
  specifies how axis scalars combine within a variation region.
