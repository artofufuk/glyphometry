glyphometry 0.7.0 validation

natural glyph measurement

the two runs below use dejavu sans 2.35, gid 152 (`Ö`) and gid 3 (space).
the space has no contours. the reported bounds apply to the whole filled
region of the first glyph in its own 2,048-unit frame. both runs stopped at
cell depth 4, with 253 cells, 72 curve pieces and 18,216 charged piece checks.

```text
interval width             0.6.2          0.7.0       unit
first moment of x   1,131,722,597  1,074,166,086      font units cubed
first moment of y   1,208,427,877  1,126,643,861      font units cubed
centroid x               9,937.42       1,382.00      font units
centroid y              10,639.21       1,792.51      font units
```

first-moment widths are rounded to the nearest whole unit. the area bounds
and subdivision tree matched exactly. the centroid also uses the enclosing
box, so its width reduction includes that constraint. an independent c++ test
integrates the line and quadratic arcs of this specific glyph. the exact area
is `10417531/12`. the exact first moments are `83963751221/120` and
`29256087891/40`. the intervals at depths 0, 4 and 6 enclose all three
values. at depth 0 the area lower bound is zero and the centroid is absent.

equivalent contour records

one input has a stationary quadratic, a quadratic arch and a closing line.
the second records the stationary point three times and splits the arch
in two. 0.6.2 left this case inconclusive. 0.7.0 supplied six parameter
interval pairs. the 0.6.2 verifier accepted them and rejected a copy with
a gap in the stationary intervals.

character inventory

one installed last-resort font has seven glyphs. 0.6.2 stopped on its
format 13 surrogate entries. 0.7.0 returned 1,112,064 scalar mappings,
all of which agreed with freetype 2.15.0 on that file. its cff font matrix
remains outside the outline reader's supported frame. the portable test
uses a small generated cmap. the system font digest is in the run log.

compatibility and replay

the new verifier reads both moment methods. a verifier from 0.6.2 rejects
the new method. for c++ clients, rebuild against the 0.7 headers and libraries.
the four complete scan reports for fira, dejavu, bangers and raleway matched
0.6.2 byte for byte. all 646 archived verifier verdicts matched. in the full
motion study, all 6,824 paired rows matched the reference.

the [run log](https://github.com/artofufuk/glyphometry/blob/v0.7.0/evidence/releases/0.7.0/run.log)
records the test configurations. the [release packets](https://github.com/artofufuk/glyphometry/tree/v0.7.0/evidence/releases/0.7.0)
contain the selected outlines and certificates. the measurement verifier
checks the supplied outlines. the native font reader performs the extraction.

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release
packets=evidence/releases/0.7.0
out/build/release/glyphometry-verify "$packets/odiaeresis.inputs.json" "$packets/odiaeresis.proof.json"
out/build/release/glyphometry-verify "$packets/constant-run.inputs.json" "$packets/constant-run.proof.json"
```
