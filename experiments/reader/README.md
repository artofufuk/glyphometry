# Independent reader experiment

The optional C++ driver opens the same pinned font independently with the glyphometry public API and the FreeType library. It compares the UPM, contour order, primitive degrees and every rational control coordinate. It checks the full glyph inventory count for each file. The two readers share no font parser. The experiment makes no assertion about hinting, pixels, shaping, or the geometry decision engine.

## Results

On macOS 26.5.2 arm64, Apple Clang 17.0.0, CMake 4.4.0 and FreeType 2.15.0, the 0.4.0 source disagreed on 9 of 20 selected GIDs. The current reader matched all 20. The inventory sweep covered 13,687 GIDs across all six corpus font files. The baseline disagreed on three GIDs in each DejaVu version. The current reader matched every GID. See [baseline](reference-0.4.0.txt), [current](reference-current.txt), [baseline inventory](inventory-0.4.0.txt) and [current inventory](inventory-current.txt). Inventory counts describe GIDs per font file. The corpus benchmark pairs GIDs across files and uses a different denominator.

The two byte-for-byte reproducible synthetic fonts are original fixtures distributed under the [project license](../../LICENSE). Their generator uses C++20 and the standard library. The DejaVu, Bangers and Fira files and their license notices are included under [fixtures](../../fixtures). The driver pins SHA-256 for all files before comparing them. The native FreeType library used for the recorded run had SHA-256 `55ed41c31c53c82c34f5c54c4726eec96fcb1e83c76979e4854866dd5f3a6c3a`.

## Replay

From the source root, with CMake, Boost and FreeType development headers installed, run the following commands.

```sh
cmake -S . -B build-reader -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_EXPERIMENTS=ON
cmake --build build-reader --config Release --target check_reader reader_coordinates
ctest --test-dir build-reader -C Release -R '^reader_' --output-on-failure
build-reader/reader_differential --inventory fixtures
```

The check regenerates both fonts in the build directory, compares their bytes with the pinned copies and runs the selected probes. `reader_coordinates` also runs during ordinary testing without FreeType. On multi-configuration generators use the executable under `build-reader/Release/`.

For the baseline, install the separately unzipped 0.4.0 source and point the standalone experiment at that installation. Run these commands from the current source root. Set `BASELINE_SOURCE` to the extracted 0.4.0 directory.

```sh
cmake -S "$BASELINE_SOURCE" -B build-old -DCMAKE_BUILD_TYPE=Release
cmake --build build-old --config Release
cmake --install build-old --config Release --prefix "$PWD/old-prefix"
cmake -S experiments/reader -B old-reader -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$PWD/old-prefix"
cmake --build old-reader --config Release
old-reader/reader_differential experiments/reader/fixtures fixtures/historical
```

The last command returns 1 and reports nine baseline mismatches.

## Coordinate contract

Raw output uses unhinted design units, x right and y up, from the horizontal glyph origin. TrueType expansion applies stored F2DOT14 linear maps and explicit offsets to unshifted child coordinates. An unspecified offset flag uses the unscaled-offset convention. The root then applies `hmtx.lsb - glyf.xMin` once. A component flagged USE_MY_METRICS supplies its own effective horizontal origin shift recursively. Inherited shifts are in the final horizontal frame. If several children carry the flag, the last is used. Rotation, shear, reflection or collapse of a metrics-supplying component and point attachment return unsupported. Supported CFF1 uses the Type 2 CharString origin and the reader's UPM-compatible font matrix rules. Exact fractional control points remain rational. The origin adapter performs no rescaling or grid fitting.

For example, TrueType synthetic GID 1 starts at stored x = 10 and has bearing 3. GID 2 places it at stored x = 110 and has its own bearing 25. The first x in the common frame is 25 for GID 2 and its flat counterpart GID 4. GID 5 selects child metrics with the same component offset, giving x = 110 + (3 - 10) = 103.

The FreeType experiment uses NO_SCALE, NO_HINTING, NO_BITMAP and IGNORE_TRANSFORM, face index 0, without user transforms. Decomposition shift 1 doubles points before calculating implied conic midpoints. Callback coordinates are then divided by two exactly. Both sides omit zero-length lines and empty contours. The experiment applies no geometric tolerance, registration or canonical contour reordering. FreeType's integer output may round other fractional transformed storage points or fractional Type 2 values. The controlled comparands avoid these rounding cases. Positive scaled offsets, an unscaled reflected nested component, a shear with integral transformed controls and a half-unit implied quadratic point have explicit coverage. Unhinted outline expansion using rationals is the product contract. A complete equivalence result for every FreeType mode and all font programs is outside this experiment.

See [OpenType glyf](https://learn.microsoft.com/en-us/typography/opentype/spec/glyf), [FreeType glyph retrieval](https://freetype.org/freetype2/docs/reference/ft2-glyph_retrieval.html), [FreeType outline processing](https://freetype.org/freetype2/docs/reference/ft2-outline_processing.html).
