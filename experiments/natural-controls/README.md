# Controlled changes derived from real font geometry

The six trials start with the unhinted outlines of DejaVu Sans 2.35, U+00D6, GID 152, 2048 units/em. All four contours occur on both sides of every comparison. The O body consists of two contours with eight quadratic segments each. Both dots have four line segments. The stored accent contains both dots in a single component.

| Trial | Controlled edit | Independently checkable observation |
|---|---|---|
| Both marks | Translate both by (25,70) | The lower-left corners become (535,1737) and (926,1737). Their relative placement is unchanged. |
| Unequal marks | Translate left by (−40,60), right by (65,90) | The corners become (470,1727) and (966,1757). Right-minus-left spacing increases by (105,30). |
| Mark scale | Store the uniform component scale 5/4 at its original origin (1319,373) | Both dot widths increase from 203 to 1015/4. The right-minus-left horizontal spacing increases by 391/4. |
| Body only | Translate both body contours by (48,0) | The body's x extrema become 163 and 1545. The dot records remain identical. |
| Rational subdivision | Split all 16 body quadratics at 1/3 | There are 32 body quadratics. Direct Bernstein evaluation checks each new polynomial against its prescribed restriction. |
| Stored source only | Change the root's accent reference from GID 5910 to GID 5911 | Both GIDs coexist in one static font. Their glyf bytes are identical. The one changed root field is the component GID. |

The per-trial reference data in `expected.json` were recorded from the historical glyph's stored points and the designed edits before the comparisons ran. Its SHA-256 is `d7b812a5fd84e5db0507a4b8018d473eec50a063780e4485f27b6e8ce6ad4d1a`. The producer never reads this file. The independent checker pins the file hash, measures extents from each serialized snapshot, fits a per-role affine from those measured extents, and checks every directed control point. The subdivision test independently evaluates each quadratic restriction at three rational parameters. Separate certificates prove fill equality or difference for every part and the whole. Fourteen additional marked-point checks verify the predeclared interior probes on changed parts and on the recomposed glyph.

The before/after role indices are body [0,1], left dot [3] and right dot [2]. Negative controls omit the right dot from the role manifest and remove its final certificate. The first yields incomplete coverage and partial attribution. The second fails the independent audit. Role names come from this specimen's explicit mapping.

The scale and source trials compare GID 152 to GIDs 154 and 153, respectively, in the deterministically rebuilt study subset. GID 152 retains the same directed outlines as the historical original. GIDs 50, 152 and 5910 retain the original glyf records byte for byte. The four remaining trials use full-glyph host snapshots. The source-only evidence concerns the enclosing two-dot accent. The file stores no separate dot references.

## Replay

From the project root, build the study executables and run the CTest.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --target make_real_control_font real_control_producer real_control_audit
ctest --test-dir build -R '^controlled_real_font_geometry$' --output-on-failure
```

To replay a checked-in report with the verifier-only audit executable, run the following command. Replace the report filename with `report-0.5.0.json` for the frozen producer.

```sh
build/real_control_audit experiments/natural-controls/expected.json \
  fixtures/historical/DejaVuSans-2.35.ttf \
  evidence/natural-controls/GlyphometryCurveControls.ttf \
  evidence/natural-controls/report-0.5.0-natural.json
```

To build the identical study executables against an installed frozen release, configure `experiments/natural-controls` as the top-level source and set `CMAKE_PREFIX_PATH` to that release's installation prefix. Run the maker, producer and auditor with the arguments shown in `test.cmake`. Each report stores the exact per-claim inputs and serialized certificates. An individual claim's `inputs` and `certificate` objects can also be passed as two compact JSON files to `glyphometry-verify`.

The three-role API reports partial attribution for scale because each individual dot occupies only part of the stored accent. Grouping both marks exposes the exact component scale. For subdivision, the three-role API also returns partial, while its whole and part representation proofs verify exact fill equality. For the source-only case its fill attribution is unchanged. The study's more specific labels combine those separate geometric and source observations.

These controls test one historical outline at its design coordinates, with explicit role mappings, no axes and no shaping. They measure attribution under known edits. Binary fill propositions have no interval width. Timings and work counters in the audits are per-case observations. Producer time includes three component explanations, certificate search and serialization. Audit time covers independent checks and replay of the preregistered probes. Claim work totals cover the seven stored comparison calls only. No speed conclusion follows from a single timing for each arm.

The source font, derivative and outline records are covered by the upstream DejaVu notice in `fixtures/historical/LICENSE-2.35.txt`. A copy accompanies the derived font.
