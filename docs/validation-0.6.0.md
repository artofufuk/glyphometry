Glyphometry 0.6.0 validation

This release tests a question about two revisions of a glyph. When each stored
contour keeps its directed shape, how far did its copies have to move, and
which correspondences remain possible? The input consists of two font files
and two glyph IDs in a common coordinate frame. The caller supplies neither a
contour mapping nor displacement vectors.

Result on the initial and medial forms of U+06BD

In DejaVu Sans 2.35 and 2.36, all four contours of each selected form were
accounted for. The body stayed fixed. Of the 24 possible permutations, six
preserved the directed control records after translation. With equal weight
on both axes, two of the six achieved the minimum of 4,886,250 squared font
units. Two dots moved by (+125, -1350) and (-125, -1350) and the remaining
dot by (0, -1100). Either side dot can participate in the exchange. The
previously documented three vertical movements were also feasible. Their sum
of squared displacements was 4,980,000, or 93,750 above that minimum.

Let H be the sum of squared horizontal changes and V the sum of squared
vertical changes. The companion certificate answers the question for every
nonnegative horizontal weight w in the cost wH + V. It uses exact rational
comparisons. Each contour counts once. On both DejaVu forms the complete
result was as follows.

| Horizontal weight | Number of optimal assignments | Interpretation |
| --- | ---: | --- |
| 0 | 4 | Four assignments attain the least vertical cost. |
| Greater than 0 and less than 4 | 2 | The two symmetric exchanges tie. |
| 4 | 3 | Both exchanges and the straight-down assignment tie. |
| Greater than 4 | 1 | Only the straight-down assignment minimizes the cost. |

The initial form was the development case. The medial form was held out of
scalar solver development. Both come from the same family and version pair.
The weight experiment was a subsequent analysis. The observed alternatives
describe the two outlines under this model. Historical identity of an
individual dot would require additional evidence from production.

Reproduction and inspection

Follow the three commands under "Recover the motion of three dots" in README.md.
Use GIDs 6199 and 6211 for the initial form or 6200 and 6212 for the medial
form. The original licensed inputs are in fixtures/historical. Units are
design units at 2048 units per em, x right and y up from glyph origin. The
result reports translations in font units and ordinary cost in squared font
units. The evidence/motion-release/weights directory contains five complete
examples with bound inputs. The standalone verifier accepted both certificates
on each. weights-replay.log gives its verdicts. The one-page three-dot-motion.pdf
in that directory draws the source outlines and the alternative assignments.
The native renderer and reproduction commands are in experiments/motion-figure.

Study population

The fixed selection record in experiments/motion-study/selection.md has SHA-256
609d29cbb0a3a486311978a719af63c55f889e64054eaf09eec0efead3c8cdcd.
Before studying weights, the ordinary solver was run over every paired GID
from the two frozen inventories. In a separate replay, the corpus program
reopened the fonts, rebuilt the bound input records and passed the saved wires
to the independent verifier implementation. A selected CLI panel also ran
the verifier as a separate process.

| Family and revisions | All paired GIDs | Certified zero cost | Certified positive cost | Incompatible | Rejected certificates | Unpaired before / after |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| DejaVu Sans 2.35 to 2.36 | 6241 | 6201 | 4 | 36 | 0 | 0 / 12 |
| Bangers 2.000 to 2.100 | 583 | 7 | 0 | 576 | 0 | 3 / 10 |
| Total | 6824 | 6208 | 4 | 612 | 0 | 3 / 22 |

The other two positive cases were the lira sign U+20BA, whose single contour
descended five units, and Lao U+0EB1, whose two contours each moved one unit
to the right. The ordinary minima were 25 and 2 respectively. Two further
DejaVu glyphs admitted multiple zero-cost index assignments. On Ö the original
dot positions gave the unique optimum at equal weights. Ignoring horizontal
movement introduced another optimal assignment exchanging the two dots.

Of the 612 incompatible pairs, 594 had different multiplicities of directed
shapes and 18 had different contour counts. Their costs remain absent. No
paired case exhausted the configured budget. All 423 Bangers fill differences
recovered in the preceding release are among the incompatible records here.
The 0.6.0 whole-fill benchmark still found 576 differences in the 583
paired Bangers GIDs. The contour-motion experiment adds a different
observation about how narrowly translation explains this corpus.

For the full scalar study run the following command from the source root.

```sh
cmake -DWORK="$PWD/motion-study-run" -P experiments/motion-study/reproduce.cmake
```

The script compares all new rows, certificates, the exact permutation control
and the selected CLI packets with the saved bytes. See evidence/motion-study
for the two inventories, four input hashes in summary.json, per-pair records
in records.zip and the clean build and replay log. In that logged Apple Silicon
run, DejaVu generation took 2.328 seconds and replay took 1.576 seconds.
Bangers took 0.074 and 0.042 seconds respectively. These are single wall-clock
observations, including decoding and wire processing. The corpus timings
are for the ordinary solver. The weight extension was tested on the five
supplementary real pairs and on the controlled cases below.

Proofs, counterexamples and support limits

The ordinary producer groups identical directed shapes and solves an exact
assignment problem. The separate verifier reconstructs eligible translations,
checks a feasible matching and dual bounds, and checks the union of edges
that occur in optimal matchings. A collection of arbitrary edges from that
union need not be a bijection. For the weight certificate the producer builds
a lower envelope of exact cost lines. The verifier independently enumerates
eligible permutations and intersects pairwise linear inequalities. This
also checks assignments optimal only at an isolated weight. See
docs/motion-model.md and docs/motion-weights.md for the argument and the
documented relationship to prior work.

Default ordinary limits are 128 contours per side, 32768 segments across both
sides, 2000000 charged operations and 256 bits per coordinate numerator and
denominator. Cancellation and budget exhaustion have explicit outcomes.
The optional weight analysis supports at most six contours per side,
64 segments per contour and 256 segments across both outlines. Coordinates
must be multiples of 1/65536 with magnitude at most 2^40 font units. Reversal,
subdivision, reshaping and source-component identity have separate meanings.
Font parsing, the rational arithmetic library, input binding and outline
serialization are shared dependencies. The independent proof checks operate
on the bound outlines. Raw-font reproduction also relies on the reader.

Native tests compared 400 three-mark lattice pairs with brute force, exercised
64 periodic control cycles at all six start positions, and distinguished a
90-bit perturbation from an exact tie. The weighted tests compared every
winner against direct scoring at 474 weights across 12 controlled pairs.
One six-contour case had 720 different cost lines meeting at weight one,
with 718 optimal only at that point. Tests also supplied incomplete or
altered proofs, unequal units, reversed directions and out-of-range inputs.
The direct output and configuration logs are in evidence/motion-release.

Build and regression runs

| Configuration | Actual CTest result | Additional checks |
| --- | ---: | --- |
| AppleClang 17 Release on macOS arm64, FreeType experiments enabled | 27/27 | Whole-fill benchmark and independent reader comparison |
| Clang 22.1.8 with AddressSanitizer and UndefinedBehaviorSanitizer, FreeType experiments disabled | 26/26 | Leak detection disabled |
| Release with a restricted program path containing no Python executable, FreeType experiments disabled | 26/26 | Installed, relocated and ran the external C++ consumer |

Fresh whole-fill decisions were 6203 equal, 37 different and 1 inconclusive in
DejaVu. The held-out seven-pair case had four equal and three different.
The FreeType fixture check recorded zero mismatches. Raw output is retained in
release-benchmark.log. Ordinary C++ build, tests, CLI, verifier and fixture
production use no Python. Only the optional figure renderer requires macOS
graphics frameworks. The ready-to-run binary package is for macOS arm64.
This release was exercised on that platform.

Source and historical records

The SHA-256 of evidence/motion-release/implementation.sha256 is
694f5caadbead97f9ea5f608a3f130b7c463620b1f29c85334b9d8dd61f325a5.
The manifest covers the source, headers, verifier, tests, build files,
consumer, motion study and figure generator. SHA256SUMS in the distribution
covers all packaged files. The earlier 0.5.0 natural source archive retains
SHA-256 cfadc4576ec76c2f73548dffc6b45c467e98f6886decc12b3f659355d0325ef4.
Its validation report is preserved in docs/validation-0.5-natural.md. The
older natural-clearance and spatial-witness records are historical evidence.
The new study and release logs have separate directories.
