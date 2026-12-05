changes

0.10.1

`match_masters` brings a variable glyph master into point correspondence
with another: contours are paired by an exact minimum cost assignment and
each is rotated, and reversed on an orientation mismatch, to the start that
best fits its partner by exact least squares over all controls. masters
exported from different editors now interpolate without manual fixes.

0.10.0

outline math for font tools grew into a full library. new are exact curve
intersections by implicitization, overlap removal and boolean operations on
fills, a floating point path with exact fallback for interactive hit tests
and nearest points, quadratic conversion that keeps tangent directions,
compatibility checks, exact interpolation and instance checks for variable
glyph masters, and the `glyphometry-glyph-info` example program.

the fill certificate now accepts handles retracted onto their node, straight
continuations between segments and cusps, which made it fail on ordinary
editor output before. it succeeds on every glyph of atkinson hyperlegible
and bangers and on all but one glyph of dejavu sans 2.35, which really
touches itself.

a new fuzz target, `fuzz_outline_math`, drives the outline functions with
random segments.

0.9.0

paired clearance of two marks on an asymmetric body, with an independent
verifier. see the 0.9.0 validation.
