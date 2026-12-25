# experiments

run the commands from the source root with cmake, ninja, a c++20 compiler
and boost headers. use a new directory for each `WORK` argument. the
`evidence/` tree contains recorded runs. the commands below write new output
in the build or work directory.

## font reader and fill comparison

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
cmake --build build --target check_benchmark
cmake -DWORK="$PWD/fill-run" -P experiments/natural-corpus/reproduce.cmake
```

the paired study rebuilds the frozen comparison code and verifies candidate
difference witnesses against outlines extracted from the pinned fonts.
the bundled replay subset has sha-256
`9e4cd6d5fcb18263e71d45c1b1d696049a983829a07898a7fa01299c6cc2516e`.
its `LINEAGE.txt` records the two earlier complete archive hashes.
the inventories contain 6,241 dejavu sans pairs, 583 bangers pairs, 7 fira
controlled pairs and 369 atkinson self-comparisons. at 8,192 work units per
pair, the previous search resolved 0 of 423 inconclusive bangers pairs,
the expanded legacy grid resolved 113 and the spatial search resolved 423.
all 576 bangers difference witnesses passed independent winding checks.
the corpus also contains 3 unpaired left gids and 10 unpaired right gids
in bangers. dejavu `U+2592` remained inconclusive at the polygon pair limit.
the denominator, work, time, memory and per-pair stops are recorded in
[the paired results](../evidence/natural-corpus/summary.json).

the optional reader comparison requires the freetype development headers.

```sh
cmake -S . -B build-reader -G Ninja -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_EXPERIMENTS=ON
cmake --build build-reader --parallel 4 --target check_reader
build-reader/reader_differential --inventory fixtures
```

the native reader and freetype agreed on 21 selected gids and an inventory of 13,687
gids across six files in the recorded run. the comparison uses unhinted
outlines in font units with each glyph's horizontal origin. the generated
[attachment test](../experiments/reader/point_attachments.cpp) compares
both static paths and the default variable instance with freetype for
1,350 combinations of point indices, index widths, matrices and offset
flags. the chosen matrices keep stored coordinates integral.
[reader inventory](../experiments/reader/inventory-current.txt)

## diacritics and production cases

```sh
build/glyphometry-natural-vertical fixtures vertical-run
build/glyphometry-verify vertical-run/2.36-left_dot-inputs.json vertical-run/2.36-left_dot-depth-24.json
ctest --test-dir build -R '^controlled_real_font_geometry$' --output-on-failure
cmake --build build --target check_production_cases
cmake -DROOT="$PWD/fixtures" -DOLD="$PWD/evidence/production-cases/old" \
  -DCURRENT="$PWD/build/production-cases" -DVERIFY="$PWD/build/glyphometry-verify" \
  -DREPORT="$PWD/build/production-paired.json" -P experiments/production-cases/audit.cmake
```

for dejavu sans `Ö` in 2.35 and 2.36, the role manifest assigns contours
0 and 1 to the body and one contour to each dot. at a shared horizontal
coordinate, the signed vertical gap is about 151.99 font units on the left
and 152.02 on the right. the bounding boxes give 147 font units. two
releases, two dots and five depth limits gave
20 certificates. the six controlled edits derived from these outlines
produced 42 checked part or whole-glyph certificates and 14 predeclared
point checks per build. grouping both dots exposes the stored accent scale.
[refinement](../evidence/natural-vertical/refinement.json) and
[controlled edits](../evidence/natural-controls/comparison.json)

of the 12 selected revision, compiler, mutation and identity cases, both
builds returned six equal fills, four different fills and two unsupported
source code pro faces carrying `SVG ` tables. the later unhinted outline
snapshots are two separate cases. the lowercase `o` snapshot yielded a
new difference witness. the production audit checks 35 available
certificates across both builds. selection, declared measurements and
post-opening additions are recorded separately in the original protocol.
[selection and measurement protocol](../experiments/production-cases/protocol.txt),
[original source records](../evidence/natural-release/source-records.zip) and
[paired records](../evidence/production-cases/paired.json)

to regenerate the old production results, use the extracted sources at
`fill-run/original/glyphometry-0.5.0` as `OLD_SOURCE` in the
[frozen runner commands](https://github.com/artofufuk/glyphometry/blob/v0.6.1/experiments/production-cases/README.md).

## contour motion

```sh
cmake -DWORK="$PWD/motion-run" -P experiments/motion-study/reproduce.cmake
build/glyphometry-motion fixtures/historical/DejaVuSans-2.35.ttf \
  fixtures/historical/DejaVuSans-2.36.ttf 6199 6211 initial-run --weights
build/glyphometry-verify initial-run/inputs.json initial-run/weights.json
```

the motion study covers the 6,241 dejavu sans pairs and 583 bangers pairs.
a bijection of directed contours up to translation and cyclic start gave
6,212 certificates. the other 612 pairs were incompatible with those
operations. four dejavu pairs had positive cost. both `U+06BD` forms had
two least-cost correspondences at equal axis weights. independent enumeration
of the four contours in each form gave six feasible
permutations and two minima of 4,886,250 squared font units. the declared
vertical correspondence costs 4,980,000. either optimum fits the released
outlines. historical identity requires separate evidence.
[selection](../experiments/motion-study/selection.txt),
[corpus summary](../evidence/motion-study/summary.json) and
[exhaustive enumeration](../evidence/motion-study/permutations.json)

the optional macos figure renderer in `experiments/motion-figure` draws
the verified initial-form contours and directional optima from the shipped
packet. [vector figure](../evidence/motion-release/three-dot-motion.pdf)

```sh
cmake -S experiments/motion-figure -B figure-build -DCMAKE_BUILD_TYPE=Release
cmake --build figure-build --target motion_figure
figure-build/motion_figure fixtures evidence/motion-release/weights/initial three-dot-motion.pdf
```

## package and input checks

```sh
cmake -DSOURCE="$PWD" -DWORK="$PWD/package-check" -P tests/packaging/check.cmake
cmake -DVERIFY="$PWD/build/glyphometry-verify" -DWORK="$PWD/packet-check" \
  -P tests/packaging/replay-certificates.cmake
```

the package checks build external cmake consumers and replay 646 archived
verdicts. the optional clang libfuzzer smoke test uses five native drivers
for the font reader, role manifests, certificate verifier, shaper and mcp
server. each runs 2,000 executions under asan and ubsan. the recorded logs
hold the first three. to repeat it with a
clang toolchain providing libfuzzer, configure a fresh `build-fuzz` directory
with `GLYPHOMETRY_BUILD_FUZZ=ON`, build it, then run
`cmake -DBIN="$PWD/build-fuzz" -DOUT="$PWD/fuzz-run" -P experiments/fuzz/smoke.cmake`.
[package verdicts](../evidence/package-0.6.1/archived-verdicts.tsv) and
[fuzz run logs](../experiments/fuzz/logs/)

## historical reports

the v0.6.1 tag preserves the complete baseline archive identities, timing
tables and original validation report.
[baseline provenance](https://github.com/artofufuk/glyphometry/blob/v0.6.1/experiments/frozen-0.5/README.md),
[paired corpus runs](https://github.com/artofufuk/glyphometry/blob/v0.6.1/evidence/natural-corpus/README.md)
and [validation](https://github.com/artofufuk/glyphometry/blob/v0.6.1/VALIDATION.md)
