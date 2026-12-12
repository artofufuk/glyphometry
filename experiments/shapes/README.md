# one drawing, three characters

This experiment uses DejaVu Sans 2.35. From the source root, build the
`shape_study` target to produce the study archive. The remaining commands
run from the extracted study directory with the installed programs on PATH.

```sh
cmake -P verify.cmake
```

The verifier checks a vertical reflection of A, a half-turn of A, the
reflection taking ∀ to Ɐ and a quarter-turn taking ➡ to ⬆. It reads the
original control points from each inputs.json file. For the arrows the
JSON report includes two maps and the saved proof covers the first one.

To compare the reports with a local copy of the font, give its path.

```sh
cmake -DFONT=/path/to/DejaVuSans-2.35.ttf -P verify.cmake
```

This also checks the ink certificate for ∀ and Ɐ and recomputes the four
matches, the family of A and the entire font inventory. The two symbols
have 676,093 square design units in common and 2,267 unique to each.
Their symmetric difference is 4,534 before alignment and zero afterwards.

The catalog gives one representative per repeated family. Its members
omit the representative. The family search includes the query itself.
Matrices take a column vector (x, y, 1) to (x', y') in design units.
