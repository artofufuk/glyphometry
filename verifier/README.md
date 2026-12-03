# Certificate verification

The installed target `glyphometry::verifier` checks exact outline-level claims. It takes the expected selected inputs separately from the evidence. The executable returns 0 for a verified claim, 1 for rejected evidence and 2 for an invocation or file read error.

```sh
glyphometry-proof-demo cap-demo
glyphometry-verify cap-demo/inputs.json cap-demo/equal.json
glyphometry-verify cap-demo/perturbed-inputs.json cap-demo/different.json
```

The demonstration uses a closed quadratic cap, a split at one half, and a second cap with one perturbed control point. The demo directory must be new. The same four records are included in `evidence/deep/representation`.

## What the checker trusts

The caller supplies the authoritative pair of raw outline snapshots and their selection contexts. With a font hash, the caller must obtain the expected digest and snapshot through its own trusted path. The verifier does not open the font or establish its authorship, component derivation, GID mapping, shaping, instancing or snapshot extraction. Two records supplied together by an untrusted sender can establish an outline proposition about those records only.

The checker's shared base consists of the public rational and outline data types, Boost.Multiprecision, Boost.JSON, the SHA-256 implementation and the canonical outline encoder. Its own linked code performs the proof checks. The independent executable has no link to the producer geometry or font libraries. It validates shape continuity, closure and degree before replay. Each nonempty contour has at least one segment. An outline can have no contours.

## Binding and units

The input schema is `glyphometry.selected-outlines/1`. It carries both raw snapshots and their selection identities. The envelope schema is `glyphometry.evidence/1`. The checker compares the envelope's binding against one derived from the expected input document. It checks the source and raw outline digests, glyph identification, selection mapping, script, language, features, snapshot method, frames, original UPM, target UPM, both affine transforms, both effective outline digests and the regularized nonzero fill rule. A missing external source digest in the C++ API selects the raw outline digest and the source kind `outline`.

Both input frames must agree. Affine coefficients use the order `xx, xy, yx, yy, dx, dy`. Coordinates are first multiplied exactly by target UPM divided by original UPM. The nonsingular affine matrix is then applied in target units. Results refer to these effective outlines. A raw comparison uses identical UPM and identity matrices. Serialize separate records when both a raw comparison and an aligned comparison are required.

An outline digest is the SHA-256 of the literal ASCII prefix `glyphometry-outline-v1` followed by length-prefixed fields. Each field is its byte length in canonical decimal, a colon and its bytes. Fields are UPM, frame, contour count, then for each contour its segment count, then for each segment its point count and every x and y in sequence. Reduced rationals use decimal numerator and positive denominator with a slash, or just the integer for denominator one. The digest identifies the recorded ordering as well as the geometry.

## Claims

| Envelope family | Independent check |
| --- | --- |
| `representation-v1` | A one-to-one contour pairing traverses every original segment once. Each parameter interval adjoins its neighbor with the declared global orientation. Restricted polynomials of maximum degree d agree at d+1 distinct exact parameters and hence agree identically. |
| `polygon-fill-v1` | For closed line polygons the checker reconstructs all vertex and interior-intersection x coordinates with exact determinants. Within each open slab it compares the complete lists of nonzero-fill transitions on a vertical slice. Segment ordering is fixed throughout a slab. Regularization determines the boundary from the open filled cells. |
| `winding-difference-v1` | An off-trace point has different nonzero-fill membership. A separately implemented, exact horizontal-ray winding counter checks both signed winding values. In a hull strictly on the ray side, internal crossings cancel in pairs. Unresolved hulls subdivide under a budget. |
| `filled-measure-v1` | The supplied quadtree tiles its exact enclosing rectangle. Definite leaves pass a new control-hull, segment and winding test. The checker recomputes all Boolean-region area, signed first-moment and available centroid intervals, including contributions from unresolved leaves. |
| `clearance-v1` | The method field selects the raw boundary distance or supported local vertical envelope proof. Each method checks its own preconditions, scope and bounds. |

An interval certifies its bounds. Its width records unresolved information. A rejected or exhausted checker supplies no verified decision. Historical primitive-chain and slab labels carry no proof by themselves. A polygon equality needs a fresh complete slab certificate or a supported representation certificate. The polygon checker is limited to 384 input edges in total, 128-bit coordinates and 4,096 critical x coordinates, subject to the overall verification budget.

## Resource limits and encoding

The default limits allow 4 MiB per document, 450,000 JSON structural tokens, 16,384 segments per side, 65,536 matched pieces, 262,144 visit operations, 192-bit input rationals and a 10-second cooperative deadline. `VerifyLimits` can tighten these budgets and provide a stop token. A hard 8 MiB document ceiling, JSON depth 24, 256-bit input ceiling, 512-bit effective-coordinate ceiling and winding depth 56 apply. The measurement and clearance routines have further method-specific caps. A byte or node cap also bounds the work between cancellation checks. Wall-clock exhaustion depends on host load.

JSON permits ordinary formatting whitespace. Tokens use the spelling emitted by Boost.JSON. The reader rejects duplicate object keys and alternative token spellings that fail canonical reserialization. Exact rational coordinates and bounds are JSON strings. Indices are integers. Unknown schemas, families and unexpected fields reject. See the executable examples for complete envelopes.

## Component explanation specimens

The native `component_evidence_replay` test calls the explanation CLI for the controlled polygon Ö and the historical DejaVu Sans 2.35/2.36 Ö. A separate test executable reads the resulting JSON. It checks the expected source hashes, U+00D6 GIDs, whole outline identities and exact role partition. It replays every raw and translated part decision, the whole decision, and the raw squared distance for each dot on both sides. It checks the reported layout and rejects an altered role assignment.

For the polygon fixture the test constructs the reference directed contours from its analytic corners, checks the stored GID observations against the pinned fixture, and independently constructs the certificates for the 80- and 110-unit vertical clearances. For DejaVu it takes the public font adapter's snapshots as inputs. It requests a candidate parameter partition and attaining witness for each reported raw-distance interval, then checks the reported endpoints and the entire proof with the independent verifier. For each natural dot and side the test also replays the full chord-envelope partition against the reported vertical bounds. The checker verifies the exterior contour and the strict containment of the counter, reconstructs the exact common x projection and encloses both section heights at shared x values. Both natural dots belong to one stored accent component. Individual component-origin comparisons remain unavailable.

These are fixture-level audits. A fresh explanation JSON on arbitrary fonts retains the verification status emitted by its producer. Role semantics come from the caller's mapping. The audits do not verify arbitrary binary font decoding or design intent.
