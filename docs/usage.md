Using glyphometry

glyphometry is a C++20 library for comparing glyph outlines and measuring
changes to their filled regions. It reads static TrueType and a subset of
CFF1, or accepts contours and component information from a native application.
It can also recover possible translations of individual contours
without a role manifest. It reports ties and produces a separate certificate
for the effect of changing the relative cost of horizontal movement.

Build

Use CMake 3.20 or later, a C++20 compiler and Boost headers from version 1.75
or later. The public coordinate type uses Boost.Multiprecision. All shipped
programs, fixtures generated during tests, and test executables are native.
CMake orchestrates the build, tests and source packaging.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/install"
```

Recover the motion of three dots

Run these commands from the source directory. Use a new output directory.
The selected initial form of U+06BD is unencoded in the two DejaVu releases.

```sh
install/bin/glyphometry-motion fixtures/historical/DejaVuSans-2.35.ttf fixtures/historical/DejaVuSans-2.36.ttf 6199 6211 motion-run --weights
install/bin/glyphometry-verify motion-run/inputs.json motion-run/proof.json
install/bin/glyphometry-verify motion-run/inputs.json motion-run/weights.json
```

The body stays fixed. Six one-to-one assignments of the three dots preserve
every directed control record. With equal axis weights, two have the same
minimum cost of 4,886,250 squared font units. Giving horizontal displacement
four times the weight of vertical displacement adds a third optimum. Above
four, moving each dot straight down is the unique optimum. The result describes
the two font files and the specified cost model. Individual dot identities
would require additional production evidence.

See the [three-dot comparison](../evidence/motion-release/three-dot-motion.pdf)
for the original outlines and the competing assignments drawn at the same scale.

The ordinary proof supports up to 128 contours per side. The optional weight
analysis supports up to six, with further coordinate and segment limits. On a
valid font pair, exit 0 means all requested certificates passed, and exit 3
means the requested analysis was unavailable. If only the weight analysis is
unavailable, the verified ordinary proof is still written. result.json records
the individual outcomes. See docs/motion-model.md and docs/motion-weights.md.

Measure a natural curved glyph

```sh
install/bin/glyphometry-natural-vertical fixtures vertical-run
install/bin/glyphometry-verify vertical-run/2.36-left_dot-inputs.json vertical-run/2.36-left_dot-depth-24.json
```

This reads the body and both dots from the actual DejaVu Sans Ö glyph.
The output contains the shared horizontal domains, signed vertical gap
intervals and separate replayable certificates at five depth limits.

Compare font versions

```sh
install/bin/glyphometry scan fixtures/historical/DejaVuSans-2.35.ttf fixtures/historical/DejaVuSans-2.36.ttf -o changes.json --html changes.html
install/bin/glyphometry-explain fixtures/components/before.ttf fixtures/components/after.ttf fixtures/components/odiaeresis.json
```

The scan retains every matched glyph pair and lists unpaired glyphs and cmap
changes. The explanation uses an explicit role manifest. It compares the body,
each mark and the full glyph at the original position. Stored component
references, aligned geometry and the author's role assignments have separate
fields.

Verify a result

```sh
install/bin/glyphometry-proof-demo split-example
install/bin/glyphometry-verify split-example/inputs.json split-example/equal.json
install/bin/glyphometry-verify split-example/perturbed-inputs.json split-example/different.json
```

For your own outline JSON files, run glyphometry-certify inputs A.json B.json
to write the input record to stdout. Run the same command with fill,
distance-squared or vertical in place of inputs to write a certificate. With
font files append --gid L R to both commands. Exit 3 means the requested
certificate was unavailable. Pass both records to glyphometry-verify.

Measure filled area

```sh
install/bin/glyphometry-measure fixtures/measure/body.json fixtures/measure/fused-cedilla.json --inputs > selected.json
install/bin/glyphometry-measure fixtures/measure/body.json fixtures/measure/fused-cedilla.json > area.json
install/bin/glyphometry-verify selected.json area.json
```

The measurement record contains area, signed first moments and available
centroid intervals for the two regions, union, intersection and differences.
The added area belongs to the visible change against the reference. The
historical identity of a fused mark can remain unknown.

Run the Turkish profile

```sh
install/bin/glyphometry-profile fixtures/atkinson/AtkinsonHyperlegible-Regular.ttf profiles/tr-morphology-1.json profiles/atkinson-regular.json csv > measurements.csv
```

Use json for the structured report. Each planned observation has a row.
Unavailable measurements retain their reason and empty bounds.

Use the library

```cmake
find_package(glyphometry 0.6 CONFIG REQUIRED)
target_link_libraries(my_program PRIVATE glyphometry::glyphometry)
```

CMake package consumers can request the core, verifier and motion_weights
components. The installed verifier target is glyphometry::verifier. A small C++ consumer
is in experiments/consumer. To build the core alone, set BUILD_TESTING,
GLYPHOMETRY_BUILD_CLI, GLYPHOMETRY_BUILD_VERIFIER and
GLYPHOMETRY_BUILD_BENCHMARK to OFF. Optional independent font reader tests
use FreeType with GLYPHOMETRY_BUILD_EXPERIMENTS=ON.

The core entry point is minimum_contour_motion in glyphometry/motion.hpp.
It returns one optimal bijection and the union of edges across all optima.
To produce the optional weight certificate, link glyphometry::motion_weights
and call contour_motion_weights_certificate on the two bound selections.

Reproduce the contour motion study

```sh
cmake -DWORK="$PWD/motion-study-run" -P experiments/motion-study/reproduce.cmake
```

The study retains every paired GID in the two frozen inventories and checks
every certified result. evidence/motion-study contains the full records.

Reproduce the corpus reports and package the source

```sh
cmake --build build --target check_benchmark
cmake -DOUTPUT="$PWD/glyphometry-source.zip" -P cmake/package.cmake
```

See ../CONTRIBUTING.md for the directory layout and build presets.
See ../VALIDATION.md for the tested platform, fresh corpus counts, support limits
and locations of the full records. The project uses the MIT license. Font
licenses and third-party notices accompany their respective files.

Reproduce the natural-font comparisons

From the source directory, run the following command with Ninja installed.
It extracts the original release, builds both implementations and the frozen
verifier, then produces the paired reports and per-glyph proof packets in the
new directory.

```sh
cmake -DWORK="$PWD/paired-run" -P experiments/natural-corpus/reproduce.cmake
```

The six controls derived from Ö run with CTest. For the twelve production
cases and the separately reported outline snapshots, see
experiments/production-cases/README.md. Their old and new results are in
evidence/production-cases/paired.json.
