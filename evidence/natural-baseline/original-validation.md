glyphometry 0.5.0 validation

This record describes local C++20 tests on macOS 26.5.2 arm64. The release
compiler is Apple Clang 17. The sanitizer and fuzz runs use LLVM 22.1.8.
Boost 1.92 supplies the public exact rational type and the report codec.
Linux, Windows, variable font instancing, a complete article corpus and
independent field use have no validation claim in this release.

Starting point

evidence/p0 contains the raw 0.4.0 JSON scans, checksum log, fresh test log
and relocated consumer trial. The six original test groups passed. The
original paired families supplied 6,831 pairs and 193 positive difference
witnesses. The reader comparison found nine mismatches in 20 targeted
cases before correction, and six mismatching GID records over the complete
six-font inventory. Both totals are zero with the corrected reader. FreeType
2.15.0 was run unhinted as an optional reference. See docs/p0.md and
experiments/reader for hash pins, flags, coordinate convention and both sets
of raw results.

Corpus

| Comparison | Pairs | 0.4 equal / different / inconclusive | 0.5 equal / different / inconclusive | Unpaired left / right |
| --- | ---: | --- | --- | --- |
| DejaVu Sans 2.35 to 2.36 | 6241 | 6200 / 37 / 4 | 6203 / 37 / 1 | 0 / 12 |
| Bangers 2.000 to 2.100 | 583 | 7 / 153 / 423 | 7 / 153 / 423 | 3 / 10 |
| Controlled Fira Sans subset | 7 | 4 / 3 / 0 | 4 / 3 / 0 | 0 / 0 |
| Atkinson Regular same-file control | 369 | 369 / 0 / 0 | 369 / 0 / 0 | 0 / 0 |

The three additional DejaVu equalities come from the cheap identity check on
outlines with 347, 543 and 288 segments. The default cap of 256 applies to
expensive search. The real-font corpus does not establish a reduction in
Bangers uncertainty from the new subdivision proof. Its 423 unresolved pairs
remain in the total. In all 423, the fallback skipped its dense grid and
exhausted the smaller candidate set. All tested memberships were classifiable
for 417 pairs. Six also had ambiguous membership queries. These counts
describe the search, not the true geometric relation. The extra 512-segment
experiment and its timings are in each paired benchmark file.

The Atkinson self-comparison has a known equal input on both sides. The Fira
subset contains three intentional translations. These controls measure
different tasks from a natural version change. Telemetry in evidence/corpus
is local process data. Peak RSS is a process high-water mark. Per-pair
timing is separate from the proof payload. Each scan method and the replay
certificate family are recorded separately. The preferred Unicode map can
match one GID to more than one peer. Unpaired GIDs retain their own inventories.

Acceptance cases

| Stage | Working output | Evidence and boundary |
| --- | --- | --- |
| P0 | Native comparison with an independent reader | experiments/reader compares simple, nested composite and CFF1 outlines. CFF2, variable sources and unsupported point attachment remain explicit. |
| P1 | Typed results, separate limits, exact segment certificates | docs/representation.md gives the supported rational subdivisions and orientation rules. No finite set of point samples certifies general equality. |
| P2 | Source-preserving graph, raw, local and aligned comparisons | evidence/components covers two dots, a changed square, a scaled square and a fused example. Only-attribution needs full signed contour coverage and evidence for the remainder. |
| P3 | Filled areas, signed first moments and centroid intervals | evidence/measure contains the actual filled-cedilla input, proof and replay. No centroid is reported when the area lower bound is zero. |
| P4 | Raw-trace distance, restricted same-x vertical clearance and Turkish profile | evidence/deep/clearance includes independently replayable proofs and refinement widths. Missing profile entries remain rows. |
| P5 | Native install, independent consumer, CLI, replayable corpus and source package | evidence/environment records executed builds and tests. The install is relocated before compiling the consumer with find_package. |

Observed examples

The controlled Ö body remains fixed. Its two square dots stay the same shape.
The left dot moves by (0,30), the right by (20,30). Origin separation changes
from 180 to 200. Vertical clearance changes from 80 to 110, and squared raw
trace distance from 6400 to 12100. The old dots refer to the same source GID
within their file. In the new file the second dot uses a different GID with
equal local shape. The separate natural DejaVu Ö has unchanged full geometry.
Its curved body is outside the supported vertical-envelope class.

The fused-cedilla fixture has visible added area [4,4], removed area [0,0] and
added-region centroid (3,-1). It preserves no file-level mark decomposition.
A residual against a changed reference body can include redraws of that body.
The Turkish profile on the unmodified Atkinson font measures 46 of 67
observations, with 28 exact intervals and 18 wider intervals. Four entries
depend on the absent capital dotted I, seven have unsupported envelopes, four
have unresolved K4 topology, four need the alternate depth policy, and two
K5 sections lack a measurement method. See docs/turkish-profile.md.

Trust and resource limits

Boost rational arithmetic and the immutable outline representation are common
to the producer and verifier. The independent executable replays external
snapshot-bound records. Source digest, selected glyph, UPM normalization,
affine transform, coordinate frame, fill and version are part of the evidence
binding. Font parsing is separately tested by the FreeType experiment. The
profile role manifest and upstream shaping choices remain caller declarations.

The public region comparison supports per-call limits, cancellation and work
statistics. Measurement budgets bound cell visits and pieces. Distance checks
bound pair regions, subdivisions and coordinate growth. The wire verifier
has separate byte, node, integer, visit and time limits. Exact endpoints, units
and uncertainty are in the machine-readable records. The library uses owning
values and borrows const arguments for synchronous calls. Recompile 0.4 C++
consumers when moving to the extended result layout.

Replay

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_EXPERIMENTS=ON
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
cmake --build build --target check_reader check_benchmark
cmake -DWORK="$PWD/clean-native" -P cmake/replay-native.cmake
```

The last command needs a new directory. It restricts PATH to native build
utilities, rebuilds, runs tests, installs to a temporary prefix, relocates
the install and compiles an external C++ consumer. See experiments/fuzz for
bounded native libFuzzer commands and the separate scope of each driver.
