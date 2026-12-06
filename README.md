glyphometry

glyphometry is a c++20 library and command-line toolkit for comparing glyph
outlines in static truetype and supported cff1 fonts. it can locate changes
in the filled region, measure the gap between a mark and its base, and recover
possible translations of matching contours. a separate executable checks the
geometric certificates.

build

use cmake 3.20 or later, a c++20 compiler and boost headers 1.75 or later.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/install"
```

compare two fonts

run these commands from the source directory.

```sh
fonts=fixtures/historical
install/bin/glyphometry scan "$fonts/DejaVuSans-2.35.ttf" "$fonts/DejaVuSans-2.36.ttf" -o changes.json
```

the json report includes matched glyphs, unpaired glyphs and changes to
unicode mappings. to inspect the spacing above `Ö` in the same two fonts,
generate and verify the left dot measurement.

```sh
install/bin/glyphometry-natural-vertical fixtures vertical-run
install/bin/glyphometry-verify vertical-run/2.36-left_dot-inputs.json vertical-run/2.36-left_dot-depth-24.json
```

in this glyph the bounding boxes give a gap of 147 font units. at the same
horizontal position, the curved body and the left dot are about 151.99 units
apart. the certified interval is narrower than 0.008 units.

to locate that minimum and measure what happens when one dot moves, run the
example on the 2.35 outlines. it writes eight measurements and their proofs.

```sh
install/bin/glyphometry-clearance-location fixtures location-run
before=location-run/baseline-left_dot
after=location-run/left_x_plus_64-left_dot
install/bin/glyphometry-verify --clearance-change "$before-inputs.json" "$before-proof.json" "$after-inputs.json" "$after-proof.json"
```

moving the left dot 64 units to the right brings it about 4.50 units closer
to the curved body. the other dot keeps the same clearance. for custom
outlines, `glyphometry-certify vertical-location body.json mark.json --x-tolerance 1/100`
writes the location proof to standard output and the width status to standard error.

to find how far both dots can move together while keeping 152 units above
the body, generate a placement certificate and replay it against the font.
the shift range in this experiment is -32 to 32 font units.

```sh
install/bin/glyphometry-paired-clearance fixtures placement.json 152 32
install/bin/glyphometry-verify-paired fixtures placement.json 152 32
```

to measure the area and first moments of `Ö` in dejavu sans 2.35, select
gid 152 and compare it with the empty space glyph, gid 3. the left region
in the certificate describes the whole `Ö`.

```sh
font=fixtures/historical/DejaVuSans-2.35.ttf
install/bin/glyphometry-measure --glyphs "$font" 152 "$font" 3 4 --inputs > inputs.json
install/bin/glyphometry-measure --glyphs "$font" 152 "$font" 3 4 > moments.json
install/bin/glyphometry-verify inputs.json moments.json
```

use the library

```cmake
find_package(glyphometry 0.11 CONFIG REQUIRED COMPONENTS core verifier)
target_link_libraries(my_program PRIVATE glyphometry::glyphometry glyphometry::verifier)
```

the header `glyphometry/glyph_math.hpp` gives font tools exact curve
splitting, degree elevation, affine transforms, contour direction correction,
tight bounds, mass properties, curvature and curvature continuity, extremes
and inflections, crossings with a horizontal line, nearest points, inter-outline
curve, fill and horizontal distances, certified hausdorff distance,
algebraically certified parallel curve and outline offsetting, certified arc
length, curve intersections, overlap removal and boolean operations, cubic to
quadratic conversion with a proved error bound, with or without kept tangents,
closed-form cubic double points, and compatibility, contour-matching and
whole-path hazard checks for variable glyph masters.
`glyphometry/fast_math.hpp` answers hit tests, nearest point and signed
distance queries in floating point and falls back to exact arithmetic when the
answer is close. `glyphometry/c_api.h` exposes a C11 ABI (and an optional
`glyphometry_c` shared library via `-DGLYPHOMETRY_BUILD_SHARED_C_API=ON`) with
path visitor callbacks and SDF rasterization for embedding as a font engine or
binding from Python, Rust, Go or Swift. see [outline math for font tools](docs/library.md).

- [outline math for font tools](docs/library.md)
- [changes](docs/changes.md)
- [geometry and support limits](docs/geometry.md)
- [examples and reproduction commands](docs/experiments.md)
- [validation](VALIDATION.md)
- [mit license](LICENSE)
