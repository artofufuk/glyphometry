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
find_package(glyphometry 0.7 CONFIG REQUIRED COMPONENTS core verifier)
target_link_libraries(my_program PRIVATE glyphometry::glyphometry glyphometry::verifier)
```

- [geometry and support limits](docs/geometry.md)
- [examples and reproduction commands](docs/experiments.md)
- [validation](VALIDATION.md)
- [mit license](LICENSE)
