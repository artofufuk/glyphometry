glyphometry 0.9.0 validation

centered marks on an asymmetric body

in dejavu sans 2.35, the two inward dot edges of `Ö` are at x = 713 and
901. their midpoint is 807, exactly the x coordinate of the body's crest.
both dots have the same floor height. even so, the translation that maximizes
the smaller of their two vertical clearances is about 0.14827143 font units
to the left. the maximum clearance is about 152.0063074522 font units.

the experiment moves both original dots together, without changing their
spacing, shape or height. displacements are restricted to [-32,32] in the
original 2,048-unit glyph frame. the source is glyph 152. the role manifest
covers all four contours. the test uses unhinted geometry and measures
clearance at the same horizontal coordinate on the mark and the body.

the 152-unit threshold was selected after inspecting the unshifted glyph.
it is the next integer above the smaller baseline clearance. the following
counts cover all allowed shifts on each zero-origin grid. positive shift
is rightward. these are design-space grids chosen for the experiment.

```text
grid step      positions tested       shifts meeting the threshold
1                           65       none
1/2                        129       none
1/4                        257       none
1/8                        513       -1/8
1/16                     1,025       -3/16, -1/8
```

the continuous feasible set is a closed interval with endpoints near
-0.2055248643 and -0.0908386169. at depth 32 the producer proves that
[-0.20552474,-0.09083875] lies inside it and that nothing outside
[-0.20552488,-0.09083860] lies in it. these decimal bounds were rounded
in the directions appropriate to an inner and an outer interval. the packet
stores rational endpoints. at depth 1 the possible number of integer
solutions was still between 0 and 65. at depth 8 one feasible point was
certified. at depths 16, 32 and 48 the two grid counts matched at every step.

independent derivation

on the two exposed quadratic caps let t run from the crest toward the flank.
the horizontal distances from the crest have the following polynomials.
the vertical clearance at the corresponding inward dot edge has the same
polynomial on both sides. the c++ test checks the original control points.

```text
left distance    630t - (253/2)t²
right distance   628t - 126t²
clearance        147 + (421/2)t²
```

at the optimum the two clearances agree, so the nonnegative parameters
agree. the inward edges stay 188 units apart. adding the distances gives
`505t² - 2516t + 376 = 0`, with a unique root in [0,1]. substituting it
gives the displacement `-t + t²/4`. the slight difference between the
horizontal coefficients accounts for the offset despite exact centering.

at clearance 152, `t = sqrt(10/421)`. the right dot permits shifts greater
than or equal to `-94 + 628t - 126t²`. the left permits shifts less than or
equal to `94 - 630t + (253/2)t²`. intersecting these inequalities gives the
continuous interval. exact rational comparisons after squaring the
nonnegative sides reproduce all 1,989 entries across the five grids.

if the dots can instead be edited independently in integer units, keeping
their heights fixed, the least spacing increase meeting the threshold is
one unit. moving only the left dot one unit left achieves it. if the pair
center must stay fixed, moving each dot one unit outward achieves the
minimum two-unit increase. the test examined all 4,225 integer pairs in
the specified displacement ranges.

comparison with the previous release

a second program uses only the 0.8.0 public scalar clearance interface and
its verifier. compiled against the released 0.8.0 libraries, it checked both
dot measurements at each of the 513 eighth-unit shifts. 512 shifts fell
below 152 and one met it. all 513 rows were decided. compiling the same
program against 0.9.0 reproduced the result file byte for byte. on the
integer grid, zero was the unique best shift. its bottleneck was in
[151.9900299,151.9900339]. the advantage of continuous placement over the
best integer shift is between 0.01627 and 0.01628 font units in this glyph.
the new packet also covers translations between all sampled positions.

scope and controls

the seven additional font and glyph pairs were fixed before running the
corpus probe. three yielded verified measurements. lowercase `ö` in
dejavu 2.35 meets the threshold throughout [-32,32]. in 2.36 the capital
and lowercase outlines each matched the corresponding 2.35 records exactly.
the four atkinson and bangers rows lacked an unambiguous pair of isolated
upper rectangles. all four remain in the corpus output. these results
establish the grid exclusion on one distinct capital outline. the experiment
does not measure perceptual preferences or display rasterization.

the producer and verifier share rational arithmetic, input types, the font
reader and role binding. the verifier derives threshold boundaries independently
from the curves. the analytic test also checks endpoint maxima, a singleton
feasible set and a near tie disturbed by a vertical shift of 2^-100.
[mathematical assumptions and prior work](https://github.com/artofufuk/glyphometry/blob/v0.9.0/docs/geometry.md#common-horizontal-translation-of-two-marks).

reproduction

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release
bin=out/build/release
"$bin/glyphometry-paired-clearance" fixtures placement.json 152 32
"$bin/glyphometry-verify-paired" fixtures placement.json 152 32
"$bin/glyphometry-paired-corpus" fixtures
"$bin/glyphometry-paired-fixed-grid" fixtures/historical/DejaVuSans-2.35.ttf
```

the [evidence directory](https://github.com/artofufuk/glyphometry/tree/v0.9.0/evidence/releases/0.9.0)
contains the placement packet, verifier output, corpus and full grid records,
and local test results. the [0.8.0 validation](https://github.com/artofufuk/glyphometry/blob/v0.8.0/VALIDATION.md)
covers the earlier single-placement localization experiment.

outline math in 0.10.0

the outline functions are checked by `glyph_math_test` and
`winding_moments_test`. they cover intersections of lines, quadratics and
cubics with exact and enclosed points, coincident curves, boolean operations
on squares, rings, a figure eight, shared edges and curved lenses, smooth
quadratic conversion against its error bound, master compatibility and
interpolation, and agreement of the floating point hit test with the exact
winding on a 41 by 41 grid. the fill certificate was run on every glyph of
three fonts: 365 of 365 in atkinson hyperlegible, 589 of 589 in bangers and
6177 of 6178 in dejavu sans 2.35. the remaining dejavu glyph, `ţ`, has a
comma that touches the stem at one point, so refusing it is correct.

all tests passed in a release build and under undefined behaviour sanitizer
on macOS with apple clang. the address sanitizer and the fuzz targets were
not run for this release, and the hosted continuous integration did not run.

outline math in 0.11.0

`glyph_math_test` and `outline_math_smoke` extend coverage to inter-outline
euclidean and horizontal distances, directed and symmetric hausdorff distances,
algebraically certified parallel curve and outline offsets (`round`, `miter`
and `bevel` joins, thin-stem collapse and ring offsets), closed-form cubic
double points, master contour/start repair, and degree-4 cubic cusp and loop
path hazards across master interpolations.

on real font outlines:
- in dejavu sans 2.35 `Ö` (gid 152), `horizontal_distance` between the left
  and right dots is exact `[188, 188]`, and `fill_distance` between the left
  dot and the body lies in `[151.229, 151.229]` (`non-overlapping`).
  `offset_outline` with `round` joins expands the baseline area `868128` to
  `966796` at `+10` and erodes it to `770888` at `-10`, preserving all 4 contours.
- in source code pro (`fixtures/production/source-code`), comparing the cff
  cubic outlines against their truetype counterparts gives a certified
  `hausdorff_distance` of `[0, 0]` on `H` (U+0048) and `[0.321196, 0.321625]`
  on `o` (U+006F); converting the cubic `o` with `to_quadratics(..., 1/2)`
  achieves a certified hausdorff error in `[0.205762, 0.206192]`, well below
  the `0.5` unit target.

all 37 ctest targets, `check_reader`, `check_benchmark`, the packaging
consumer matrix (`tests/packaging/check.cmake`), and `glyph_math_test` plus
`outline_math_smoke 200` under `-fsanitize=undefined` passed on macOS apple
clang with zero warnings in `src/geometry/`. (address sanitizer was omitted
locally because `libclang_rt.asan_osx_dynamic.dylib` stalls in `dyld` on
macOS 26.5.2.)
