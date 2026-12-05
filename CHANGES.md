changes

0.10.1

`match_masters` brings a variable glyph master into point correspondence
with another: contours are paired by an exact minimum cost assignment and
each is rotated, and reversed on an orientation mismatch, to the start that
best fits its partner by exact least squares over all controls. masters
exported from different editors now interpolate without manual fixes.

`interpolation_hazards` certifies the whole interpolation path instead of
sampled instances. area collapse, retracting and reversing handles, smooth
nodes that break and tangents that oppose are located at exact or enclosed
values of `t`, using that each of these quantities is at most quadratic in `t`.

`self_intersection` locates the loop or cusp of a cubic in closed form, with
exact parameters where they are rational and enclosures otherwise. the
outline fuzz target now also drives `self_intersection`, `match_masters` and
`interpolation_hazards`, and traps when an exact loop does not close.

fixed: `nearest` could run for minutes. its lower bound treated a triangle
of collinear controls as containing every point on their line, so a query on
that line but outside the controls, as next to a retracted handle, kept the
bound at zero and subdivision went on to the step budget with ever longer
rationals. such triangles are now skipped and the chords bound them. a new
test, `outline_math_smoke`, replays the outline fuzz target on the finding
and on 200 fixed inputs in every ctest run, without libFuzzer.

`name(HazardKind)` gives the stable lowercase name of a hazard for reports.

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
