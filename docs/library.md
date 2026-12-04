# outline math for font tools

`#include <glyphometry/glyph_math.hpp>` collects exact operations that a font
editor, a linter or a build step can call on an `Outline`. coordinates are
`cpp_rational` values in design units, x right and y up. a segment holds 2, 3
or 4 controls for a line, a quadratic or a cubic. no function rounds unless
its comment says so.

```cpp
#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>

using namespace glyphometry;

Font font{std::filesystem::path("MyFont.ttf")};
Outline o = font.outline(152);

auto box = bounds(o);                                 // tight box, exact for quadratics
auto fixed = with_direction(o, Direction::postscript);  // ready for a cff build
auto m = mass_properties(o);                          // area, centroid, inertia
auto tt = to_quadratics(o, Rational(1, 2));           // cubics within half a unit
auto qa = with_extrema(o.contours[0]);                // nodes at extremes
```

## curves

| function | result |
| --- | --- |
| `evaluate(s, t)` | point at `t` in [0,1] by de casteljau |
| `tangent(s, t)` | first derivative at `t` |
| `split(s, t)` | two segments meeting at `evaluate(s, t)`, `t` in (0,1) |
| `subsegment(s, lo, hi)` | the part between `lo` and `hi`, reparametrized to [0,1] |
| `elevate(s)` | the same curve with one more control |
| `reversed(s)`, `reversed(c)` | the same curve or contour traced backwards |
| `transformed(o, a)` | every control mapped by an `Affine` |

splitting at a rational `t` gives rational controls, so cuts made by an editor
stay exact. a quadratic `P0 P1 P2` elevates to the cubic
`P0, (P0 + 2 P1)/3, (2 P1 + P2)/3, P2`, which is how a truetype outline is
stored in cff without changing its shape. bézier curves commute with affine
maps, so `transformed` is exact for slant, scale, rotation and mirroring.
a mirror reverses every contour direction.

## contour direction

`orientation(c)` is the sign of the signed area, +1 for counterclockwise.
truetype fills clockwise outer contours and postscript fills counterclockwise
ones. `with_direction(o, d)` first proves with `fill_moments` that the contours
are simple and disjoint. it then reverses contours so that even nesting depth
is filled and odd depth is a hole. the result draws the even-odd fill of the
input under the nonzero rule. crossing, touching or self-intersecting contours
return nothing instead of a guess. the reader fixture
`experiments/reader/fixtures/cubic-cases.otf` gid 1 is an example: its cubic
crosses the closing line, which the certificate reports.

## bounds

`bounds(o, tolerance)` returns a box containing the outline. the endpoints of a
segment are always attained. if all controls of an axis lie between them, the
endpoints are the extremes. otherwise the extremes are at roots of the
derivative:

- a quadratic has one root, `t = (p0 - p1) / (p0 - 2 p1 + p2)`, always rational.
- a cubic has a quadratic derivative `a t² + b t + c`. when the discriminant
  `b² - 4ac` is the square of a rational the roots are exact.
- otherwise each irrational root is simple and lies on one side of the vertex
  `-b / 2a`. bisection on the sign of the derivative brackets it, and the
  control hull of the subcurve over the bracket encloses the value. the
  bracket shrinks until the hull is narrower than `tolerance`.

`exact` is true when every side is attained. otherwise every side lies at
most `tolerance` beyond the true extreme, never inside it.

## mass properties

`mass_properties(o)` returns the area, centroid and central second moments
`xx = ∫(x - cx)²`, `xy = ∫(x - cx)(y - cy)` and `yy = ∫(y - cy)²` of the
nonzero fill as exact rationals. it uses the certified face decomposition of
[exact fill measures](geometry.md#exact-fill-measures), so overlapping
same-direction contours count once. `principal_angle` returns, in floating
point, the direction `½ atan2(2xy, xx - yy)` of greatest spread. the centroid
can serve as an optical center for spacing and the principal angle as an
estimate of the stress or slant of a stroke. for a rectangle of width `w` and
height `h` the moments are `w³h/12` and `wh³/12`.

## nodes and extreme points

`joins(c)` classifies node `i`, between segment `i` and the next, from the
incoming and outgoing tangents `u` and `v`. the node is smooth when
`u × v = 0` and `u · v > 0`, a cusp when `u × v = 0` and `u · v < 0`, and a
corner otherwise. a zero end derivative, as when a handle is retracted onto
its node, falls back to the nearest distinct control. the tests are exact, so
a node is never reported smooth because two directions are merely close.

`extrema(s)` returns the parameters in (0,1) where x or y has a local
extreme: sign changes of the derivative. quadratic extremes are always
rational. a cubic derivative `a t² + b t + c` has rational roots when its
discriminant is a rational square, and a double root is an inflection of that
coordinate, not an extreme. irrational extremes are only counted.
`with_extrema(c)` splits each segment at its rational extremes, the usual
font quality rule that every horizontal and vertical extreme carries a node.
slanting a glyph moves its extremes off the nodes. after `with_extrema` every
remaining segment of a quadratic outline is monotone in both axes.

`contains(o, p)` answers the nonzero fill test exactly and returns nothing for
a point on the outline, where a hit test should prefer the outline itself.

## arc length

the length of a bézier curve is not a rational number in general.
`arc_length(s, tolerance)` returns rationals `lower ≤ L ≤ upper`. the chord
never exceeds the arc and the control polygon never falls short of it,
because the curve lies in the convex hull of every subdivision. the curve is
halved until the gap is within a share of the tolerance that halves with
each level, so the shares sum to the tolerance. square roots are enclosed by
integer square roots scaled by 2⁶⁴. the perimeter of `Ö` in dejavu sans 2.35
lies in an interval narrower than 1/1000 unit around 9803.948.

## truetype output

`to_quadratics(c, tolerance)` replaces each cubic by quadratics. on a piece
`P0..P3` the quadratic with control `Q = (3 P1 + 3 P2 - P0 - P3) / 4`, written
as a cubic, differs from the piece by `D/2 · t(1-t)(1-2t)` with
`D = P3 - 3 P2 + 3 P1 - P0`. the factor peaks at `√3/18`, so corresponding
points are at most `√3/36 |D|` apart. this bounds the hausdorff distance
too. equal parameter pieces of a cubic scale `D` by `1/n³`, so the function
takes the smallest `n` with `|D|²/432 ≤ n⁶ tolerance²`, an exact rational
test. the pieces meet at points of the cubic, but their tangents there
generally differ from the cubic's, so a join between pieces is a corner
within the tolerance rather than an exact smooth node.

`truetype_points(c)` writes the on-curve and off-curve points of a quadratic
contour, leaving an on-curve point implied when it is the midpoint of the two
neighbouring controls. `from_truetype_points` reads such a list back with the
rule of the font reader. the tests check that the round trip reproduces
every contour of `Ö` in dejavu sans 2.35 exactly.

## example program

`glyphometry-glyph-info font gid` prints, for one glyph, the contour
directions, smooth nodes, cusps, extremes off nodes and the quadratic count
for truetype output, then the bounds, perimeter, fill certificate, area,
centroid and principal axis.

```sh
install/bin/glyphometry-glyph-info fixtures/historical/DejaVuSans-2.35.ttf 152
```

for `Ö` it reports truetype directions, the exact box 115 .. 1497 by
-29 .. 1870 and the area 10417531/12.
