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

## example program

`glyphometry-glyph-info font gid` prints the contour directions, bounds, fill
certificate, area, centroid and principal axis of one glyph.

```sh
install/bin/glyphometry-glyph-info fixtures/historical/DejaVuSans-2.35.ttf 152
```

for `Ö` it reports truetype directions, the exact box 115 .. 1497 by
-29 .. 1870 and the area 10417531/12.
