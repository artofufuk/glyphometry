# directional support

For a direction (u, v), `directional_support` finds the smallest and
largest values of ux + vy on the Bézier segments of a glyph. Each
answer includes all segment locations that attain it. This gives
axis-aligned bounds, overshoot checks and clearances against slanted
guides without flattening the outline.

## slanted sidebearings

Suppose the stems move right by one unit per four units of height.
Use x - y/4 as the horizontal coordinate in that frame. For an advance
of 16, the following example checks for at least two units of space
on either side.

```cpp
#include <glyphometry/support.hpp>

int main() {
    using namespace glyphometry;
    const Point a{2, 0}, b{12, 0}, c{14, 8}, d{4, 8};
    Outline glyph;
    glyph.contours = {{{a, b}, {b, c}, {c, d}, {d, a}}};

    const auto result = directional_support(glyph, {1, Rational(-1, 4)});
    if (!result.range) return 2;
    const auto &span = *result.range;
    const bool left = span.minimum.value.compare(2) >= 0;
    const bool right = span.maximum.value.compare(16 - 2) <= 0;
    return left && right ? 0 : 1;
}
```

Link `glyphometry::glyphometry`. The projected range is [2, 12].
The left clearance is 2 and the right clearance is 4. These are
horizontal distances to the lines x = y/4 and x = 16 + y/4.
For a slant anchored at height h, add h/4 to both projected extrema.
The direction is used as supplied. Divide the projection by the
direction length for a perpendicular distance.

The query measures the raw trace, including retraced or cancelling
contours. The [OpenType glyf header](https://learn.microsoft.com/en-us/typography/opentype/spec/glyf#glyph-headers)
uses on-curve and off-curve control points for its box. Those bounds
can be wider than the trace. A geometric clearance does not replace
stored layout metrics or predict the effect of hinting.

## result contract

- `minimum.value` and `maximum.value` are exact. Use `compare(level)`
  to get -1, 0 or 1 for a value below, at or above a rational level.
  Two support values can also be compared directly.
- `locations` lists ties in contour, segment and parameter order. At
  a shared node the outgoing segment owns the hit at t = 0. If the
  projection is constant over an entire segment, its record uses
  t = 0 and `whole_segment = true`. All indices start at zero.
- Each value and parameter has `bounds(bits)`. Rational results have
  equal endpoints. Otherwise the interval has width at most 2^(-bits).
  `width(bits)` encloses the difference between the extrema with the
  same error bound. `compare_width(level)` decides its exact relation
  to a rational threshold, including when both extrema are irrational.
- Precision defaults to 24 fractional bits. The accepted range is
  0 through 64. Invalid precision, a negative radicand or a zero
  direction throws `std::invalid_argument`.
- An empty outline gives no range and `StopReason::none`. A malformed
  outline, a cancellation or an exhausted budget gives no range and
  a stop reason. The piece limit applies to the combined number of
  reported hits, including both ends of a zero-width range.

## bounds over a design cell

For a bilinear cell with corresponding controls, check the same
direction at its four corners to bound the entire cell. At a fixed
segment and parameter the projection is a convex combination of its
four corner values. The global minimum and maximum must therefore be
attained at corners, possibly different ones.

The largest width also occurs at a corner. Fix two trace positions
in the same instance. The difference of their projections is bilinear
and bounded above by its largest corner value. Maximizing over both
positions gives the claim. To test a width limit, call
`compare_width(limit)` at each corner. Subtracting extrema belonging
to different instances can overestimate the largest width.

The smallest width can occur inside the cell. A line segment with
endpoints swapping places along one axis has zero width halfway
across. Apply these rules separately to each piece of a piecewise
bilinear model, before any rounding or hinting.

## computation

Projection commutes with Bézier evaluation. If every projected control
lies between the endpoints, the positivity of the interior Bernstein
weights excludes any further extreme except on a constant segment.
Otherwise the derivative has at most two isolated roots. For a cubic
f(t) = a t³ + b t² + c t + d with a nonzero leading coefficient, put

    m = -b / (3a)
    q = (b² - 3ac) / (9a²)

When q is positive, the candidate parameters are m ± √q. At an offset
w from m with w² = q, the value is f(m) - 2aqw. A repeated derivative
root cannot reverse direction. Degree reduction, quadratics and lines
use the lower-degree formulas.

Each candidate is a rational offset plus or minus a square root of
a nonnegative rational. To compare candidates, bring one radical to
each side and check signs before squaring. When both sides have the
same nonzero sign, comparing their squares leaves at most one radical.
Reverse the comparison if both sides were negative. This retains exact
ties even when the inputs use different radicands. Integer square roots
are needed only to produce output intervals.

The query visits each segment once after validation. It retains the
current extreme locations, subject to the piece budget. Arithmetic
cost depends on the sizes of the rational operands.

## references

- [FreeType outline processing](https://freetype.org/freetype2/docs/reference/ft2-outline_processing.html#ft_outline_get_bbox)
  describes the distinction between control and curve bounds.
- [Marcucci, Graphs of Convex Sets with Applications to Optimal Control and Motion Planning](https://groups.csail.mit.edu/robotics-center/public_papers/Marcucci24a.pdf#page=153),
  sections 11.3.3 and 11.3.4, covers the convex hull and derivative
  properties of Bézier curves.
- [CGAL number types](https://doc.cgal.org/latest/Number_types/classCGAL_1_1Sqrt__extension.html)
  describes comparisons in quadratic extensions. The implementation
  here uses the existing rational type in glyphometry.
