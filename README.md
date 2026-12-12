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
unicode mappings.

measure the area that moved

the two versions of the turkish lira sign have equal total area. to find
how much ink changed position, select each glyph by unicode.

```sh
old=fixtures/historical/DejaVuSans-2.35.ttf
new=fixtures/historical/DejaVuSans-2.36.ttf
install/bin/glyphometry-ink "$old" U+20BA "$new" U+20BA
```

```text
added     [10826.277335215, 10826.277726342]
removed   [10826.277139652, 10826.277530779]
changed   [21652.55467043, 21652.555061557]
iou       [0.968720476, 0.968720478]
replay    verified
```

areas are in square design units of the first font. use `--min-iou 0.97`
to fail a build if overlap is below 97 percent. the exit code is 0 for
pass, 1 for fail, 2 for an error and 3 for an unresolved measurement.
the decision uses rational bounds before display rounding.

to inspect only a two-unit strip through the stem, save and check a proof.
the strip gained ten square units and lost ten.

```sh
install/bin/glyphometry-ink "$old" U+20BA "$new" U+20BA --window 399 0 401 1498 --proof > stem.json
install/bin/glyphometry-ink "$old" U+20BA "$new" U+20BA --window 399 0 401 1498 --replay stem.json
```

measure a change along a line

the turkish lira sign moved down five design units between these two
releases. take a vertical section through the stem at x = 400.

```sh
install/bin/glyphometry-section "$fonts/DejaVuSans-2.35.ttf" 2959 "$fonts/DejaVuSans-2.36.ttf" 2960 400 0 0 1
```

```text
begin  end  left_winding  right_winding
0  5  0  -1
5  1493  -1  -1
1493  1498  -1  0
```

the two sections have equal length. five units of ink appeared below the
old lower edge and five disappeared at the top of the stem. the last four
arguments give the origin and direction of the probe. use `1 0` for a
horizontal cut. curved boundaries give rational error bounds.

inspect mark placement

to inspect the spacing above `Ö` in the same two fonts, generate and verify
the left dot measurement.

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
find_package(glyphometry 0.13 CONFIG REQUIRED COMPONENTS core verifier)
target_link_libraries(my_program PRIVATE glyphometry::glyphometry glyphometry::verifier)
```

use `glyphometry/ink.hpp` for area changes, `glyphometry/section.hpp` for
line sections and `glyphometry/glyph_math.hpp`
for curve operations, distances, area and interpolation checks.
`glyphometry/fast_math.hpp` supports interactive hit testing. the c11 interface
in `glyphometry/c_api.h` includes a path visitor and signed distance fields.
build with `-DGLYPHOMETRY_BUILD_SHARED_C_API=ON` to install `glyphometry::c_api`.

- [ink measurements and proof replay](docs/ink.md)
- [outline math for font tools](docs/library.md)
- [changes](docs/changes.md)
- [geometry and support limits](docs/geometry.md)
- [examples and reproduction commands](docs/experiments.md)
- [validation](VALIDATION.md)
- [mit license](LICENSE)
