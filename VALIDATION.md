glyphometry 0.6.2 validation

the release was built on macos arm64 with appleclang 17. the freetype
configuration passed all 27 ctest cases. the scanner produced byte-identical
json to v0.6.1 for the fira fixture, dejavu sans 2.35/2.36, bangers
2.000/2.100 and the incomplete raleway self-comparison. the comparison
covered the entire report, including unpaired glyphs and unicode mappings.

the standalone c++ verifier replayed 646 archived certificates against their
outline inputs. all 616 winding witnesses, 20 curved-clearance intervals,
five contour-motion certificates and five weight certificates matched the
recorded verdicts, in order. the sha-256 of the resulting tsv is
`7e3fb156f6318433bd3a7aabcd428a7aba2fc43c53ca767165ffc89744189af7`.

for `Ö`, the two dejavu releases use the same contour roles and yield the same
intervals. at depth 16 the left and right interval widths are each below
0.008 font units. the quantity is the minimum signed vertical gap on the
shared horizontal domain of each dot and the curved body.

for bangers, the comparison covers 583 paired glyphs. the spatial search
identified a difference in 576 and equality was established for seven.
among the 423 pairs the frozen search left inconclusive, the expanded
legacy grid found 113 differences. the spatial search found a winding
witness for all 423. three left and ten right glyphs had no partner.
these counts describe one pair of font releases. in the original timed
run, comparison took 224.3 ms with the legacy search and 408.4 ms with the
spatial search. certificate generation and replay took 107.5 and 460.6 ms.

a separate build with a restricted program path passed all 26 tests and
ran a relocated c++ consumer without a python interpreter. the motion
study reproduced all 6,824 paired rows, including 612 outside the translation
model. the verifier accepted the other 6,212 certificates.

downstream integration

```text
consumer               0.6.0                  0.6.2
embedded project       target name conflict   parent test passed
installed verifier     package lookup failed  linked and ran
both static archives   duplicate symbols      linked and ran
```

the embedded project registers one test of its own. the installed client
requests the verifier by its component name. the archive check forces both
static libraries into the same executable.

reproduce from the source root

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release
cmake -DVERIFY="$PWD/out/build/release/glyphometry-verify" \
  -DWORK="$PWD/out/proof-replay" -P tests/packaging/replay-certificates.cmake
```

the [release test log](https://github.com/artofufuk/glyphometry/blob/v0.6.2/evidence/releases/0.6.2.log)
records the local run. the [experiment guide](https://github.com/artofufuk/glyphometry/blob/v0.6.2/docs/experiments.md)
gives the corpus, budgets and additional replay commands.
the [geometry reference](https://github.com/artofufuk/glyphometry/blob/v0.6.2/docs/geometry.md)
defines the accepted outlines, certificate checks and stopping conditions.
