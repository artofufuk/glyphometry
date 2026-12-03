glyphometry 0.8.0 validation

minimum clearance on a natural outline

the input is dejavu sans 2.35, glyph 152 (`Ö`), in its original 2,048-unit
frame. the manifest assigns contours 0 and 1 to the body, 3 to the left dot
and 2 to the right dot. together they cover the entire glyph. the following
placements were applied to copies of that glyph. the unedited outline is the
baseline. positive x points right and positive y points up.

```text
selection                  signed gap in font units       possible x            exact x
baseline left dot          [151.98970, 151.99020]         [712.99399, 713]       713
baseline right dot         [152.02239, 152.02289]         [901, 901.00656]       901
left dot 64 units right    [147.48661, 147.48678]         [776.99232, 777]       777
left dot 16 units up       [167.98970, 167.99020]         [712.99399, 713]       713
```

the decimals are rounded outwards. the proof packets retain exact fractions.
the last column comes from a separate test specific to this font. the test
checks that the dot has a flat lower edge, that one quadratic arc is strictly
monotone over the common x range, and that no other arc can reach that cap.
it then encloses the endpoint ordinate with 64 rational bisections. the
general curve verifier establishes the x enclosure in the preceding column.

with the original left dot, the default height target alone used 382 visits.
asking also for an x width of 0.01 used 406 and reduced the horizontal width
from about 0.1954 to about 0.0060 font units. all eight measurements reached
the x target. the right dot and body kept their original records in both
edits. the unchanged copy reproduced both baseline measurements. two runs
produced the same 17 files byte for byte.

two-packet comparison

each comparison first replayed both location certificates. moving the left
dot right reduced the signed clearance by between 4.5029 and 4.5036 font
units. moving it up increased the clearance by between 15.99950 and 16.00050.
both edits gave exactly zero change for the right dot. a separate curved
control moved its mark up by one billionth of a unit. its two enclosures
overlapped and the comparison returned `indeterminate`. different frame,
different units per em and a value-only certificate were rejected.

analytic controls and support limits

on a quadratic roof `y = 4 - x²` with a unit-wide mark at height 6, the
minimum is at the point of the common interval nearest zero. starting the
mark at -1/2, 0, 1/2 and 1 yielded bounds containing 2, 2, 9/4 and 3.
a second roof has two equal minima at x = -4/3 and 4/3. both remained in
the cover and the midpoint was excluded. a flat polygon minimum retained
its entire span. the verifier rejected a correct analytic singleton
submitted with a partition too coarse to establish it.

on curves, each retained interval may include positions that do not attain
the minimum. the curved method requires a supported exterior in each
selection. a node or depth stop can leave a wider enclosure. the general
certificate checks the supplied outlines. the font reader and role selection
are upstream of this proof. producer and verifier share the rational number
type, wire schema and input binding.

reproduction

the local macos arm64 release passed 32 tests with the optional freetype
reader check enabled. the address and undefined behavior sanitizer build
passed 31, as did the build run with only native tools on the program path.
an installed verifier-only c++ client replayed the left-dot packet and read
its upper x bound of 713 in the 2,048-unit frame.

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release
bin=out/build/release
"$bin/glyphometry-clearance-location" fixtures location-run
a=location-run/baseline-left_dot
b=location-run/left_x_plus_64-left_dot
"$bin/glyphometry-verify" "$a-inputs.json" "$a-proof.json"
"$bin/glyphometry-verify" --clearance-change "$a-inputs.json" "$a-proof.json" "$b-inputs.json" "$b-proof.json"
```

the [release evidence](https://github.com/artofufuk/glyphometry/tree/v0.8.0/evidence/releases/0.8.0)
contains the input bindings, eight certificates, exact results and local test
record. all 646 archived verifier verdicts matched the reference. the 20
original scalar clearance certificates for dejavu 2.35 and 2.36 reproduced
byte for byte. the [0.7.0 validation](https://github.com/artofufuk/glyphometry/blob/v0.7.0/VALIDATION.md)
records the earlier moment, contour and reader experiments.
