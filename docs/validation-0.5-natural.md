glyphometry 0.5.0 validation

This report compares the frozen 0.5.0 source with the natural-font update on
3 December 2026. Both builds retain the 0.5.0 public version. Their package
and input manifests distinguish the two implementations. The starting source
archive has SHA-256 7b24abff739052a7dd33e40e7c091b5224ef7205e8c483d53965b47dd0af3fb4.
It is included under experiments/frozen-0.5. The original validation document
is preserved in evidence/natural-baseline/original-validation.md. Fresh
baseline tests and scans are in that directory beside it. The inventory in
experiments/frozen-0.5/README.md maps the original claims to source and tests.

Natural DejaVu Sans Ö

In both the 2.35 and 2.36 TrueType releases, U+00D6 maps to GID 152. The
hash-bound role manifest partitions the complete glyph into body contours 0
and 1, right dot 2 and left dot 3. All coordinates below are raw font units
at 2048 units per em, relative to the glyph origin, x right and y up. The
measurement reads Ö directly.

For each dot, the reported quantity is the infimum over the common closed x
domain of the lowest point in the filled dot minus the highest point in the
filled body at the same x. Both releases produced the following intervals.
The previous build returned unsupported_envelope for all four selections.

| Dot | Shared x domain | Certified lower bound | Certified upper bound | Width in font units |
| --- | --- | ---: | ---: | ---: |
| Left | [510, 713] | 20399446957/134217728 | 5100127285/33554432 | 1062183/134217728 |
| Right | [901, 1104] | 20403700741/134217728 | 5101191573/33554432 | 1065551/134217728 |

The global bounding-box subtraction gives 147. The local intervals are
approximately 151.99 and 152.02. Raw-trace Euclidean distance is a separate
operation. Depth limits of 0, 4, 10, 16 and 24 gave 328, 346, 370, 382 and
382 charged visits. The node cap stayed at 8192. Both widths fell from 210.5
to below 0.008. At depth 16 the requested width of 1/64 was met, so raising
the limit to 24 produced the same certificate bounds. The independent verifier
accepted all 20 records. A separate test bracketed the roots of the original
quadratics by rational bisection. The normal component explanation and its
audit also returned the four natural dot/body vertical proofs.

The curved method accepts one certified exterior per selection, with a
strictly convex chord polygon, admissible x-monotone arcs and strictly
contained interior traces. Other curved envelopes can remain unsupported.
The mathematical checks and counterexamples are in docs/natural-envelope.md,
tests and evidence/natural-vertical-audit. Per-run intervals, costs and
standalone replay logs are in evidence/natural-vertical. The previous
unsupported calls are timed in evidence/natural-baseline/vertical-cost.csv.

Paired scans

The two arms used identical input hashes, GID pairing, segment and precision
limits and deterministic work caps. The default cap was 2000000 work units per
comparison with the wall deadline disabled. A verdict concerns the regularized
nonzero fill of the selected raw outlines in their common frame.

| Corpus | Paired | Frozen equal / different / inconclusive | Updated equal / different / inconclusive | Unpaired left / right |
| --- | ---: | ---: | ---: | ---: |
| Bangers 2.000 to 2.100 | 583 | 7 / 153 / 423 | 7 / 576 / 0 | 3 / 10 |
| DejaVu Sans 2.35 to 2.36 | 6241 | 6203 / 37 / 1 | 6203 / 37 / 1 | 0 / 12 |
| Fira controlled pair | 7 | 4 / 3 / 0 | 4 / 3 / 0 | 0 / 0 |
| Atkinson identity control | 369 | 369 / 0 / 0 | 369 / 0 / 0 | 0 / 0 |

Each of the 7200 paired decisions is retained. DejaVu U+2592 exhausted the
polygon pair budget in both builds. The frozen standalone verifier accepted
all 576 Bangers difference certificates, all 37 DejaVu ones and all 3 Fira
ones. The verifier takes the selected outline snapshots as inputs. Decoding
a font and assigning part roles are separate, recorded steps.

For the 423 Bangers survivors, the old representation search produced no
certificate. On 417 pairs all attempted point queries were classifiable. Six
pairs contained seven ambiguous queries. The old grid admission limit was
100 cells, versus 450 to 52658 cells proposed. The new search considers open
rectangles that miss both traces and submits their interior points for an
independent winding check. A point with opposite fill memberships certifies
a difference. The proof covers the point. The producer records the rectangle.
Equal sampled memberships do not produce an equality verdict. Area and moment
bounds remain available as measurements, separate from this decision.

| Search on the 423 original survivors | Per-pair work cap | Proved different | Total charged work |
| --- | ---: | ---: | ---: |
| Frozen search | 8192 | 0 | 509594 |
| Frozen search with grid admission raised to 65536 | 8192 | 113 | 2911600 |
| Updated search | 8192 | 423 | 747761 |

The updated search used at most 3944 units on one recovered pair. Disabling
the new fallback restored all 423 inconclusives. Raising the frozen work cap
alone to 4000000 also left all 423 unresolved. The fixed 21-case diagnostic
panel yielded 8 differences under the expanded old grid and 21 under the new
search. On the complete 583-pair Bangers run, comparison took 224.3 and
408.4 ms respectively. Certificate generation and replay took 107.5 and
460.6 ms. Peak process RSS was 8257536 and 9469952 bytes. These are local
observations. A separate three-run full CLI timing had median wall times of
0.28 and 0.58 seconds while other builds were active.

An adverse equal-fill example used 30 identical quadratic arch contours on
one side and 31 on the other. Both searches returned inconclusive. The
spatial search reached its 31-row limit, increasing work from 1224 to 97900
and local time from 1.65 to 132 ms. The deadline and cancellation variants
stopped inside spatial search. Source and raw timings are in
experiments/spatial-cost and evidence/natural-release. The full census, fixed
panel, old-search diagnosis, proof packets, verifier verdicts and reproduction
commands are in evidence/natural-corpus and experiments/natural-corpus.

Controls derived from real geometry

The six cases use copies of DejaVu Sans Ö curves and explicit role mappings.
They test group translation, different translations of the two dots, group
scale, body-only change, exact curve subdivision and a stored component
source substitution with unchanged visible geometry. Both builds passed all
six, with 42 independently replayed whole or part certificates and 14
predeclared point probes per build. The unequal translations changed the
right-minus-left displacement by (105, 30) font units. Substitution of GID
5911 for 5910 kept the directed outline records identical.

The more specific change labels use the experimental role auditor. It checks
the complete glyph and all assigned parts. The three-role public API returns
partial for the scale and subdivision cases. Grouping the two dots exposes the
stored accent scale. The comparison table distinguishes public API results,
geometry proofs and source identity. See evidence/natural-controls/comparison.json
and experiments/natural-controls for the declared edits and replay.

Production and revision cases

The 12 preregistered rows comprise four actual release or distribution
revisions, four compiler or export comparisons, two independently held-out
distribution comparisons, one constructed split and reorder, and one identity
control. Across these twelve, both builds returned six verified equalities,
four verified differences and two unsupported results. Fixtures and licenses
are under fixtures/production. Cases used for development and correlated
compiler outputs are identified in the selection and results.

In the initial form of DejaVu U+06BD, the body kept its directed records. The
three matched dot contours moved vertically by -1600, -1100 and -1100 units.
The raw difference and four part comparisons replayed independently. For Source
Sans İ, one build retained two component references and the decomposed build
stored a simple glyph. Their flattened fills were verified equal. In Shantell,
grid rounding gave a verified difference even though the symmetric-difference
area interval at the chosen depth included zero.

Both full Source Code Pro holdout rows stopped at the reader's SVG-table
exclusion. After opening them, a separately labelled study exported four
unhinted outline snapshots with FreeType. On those snapshots H was equal in
both arms. For o the previous build was inconclusive at 470 work units. The
updated build proved a difference at 1146 units. The old verifier accepted the
signed winding witness. The independently checked area interval [0, 447525/4]
in squared font units remained too wide to decide equality. The primary
denominator is still twelve. No cutoff was fitted to the supplemental rows.

See evidence/production-cases/README.md for every old/new verdict, evidence
type, work, timing and RSS. paired.json contains the 12 primary cases and two
supplements, numerical widths, stop reasons and proof metadata. All 35
available certificates across the two builds were accepted by separate
invocations of the frozen verifier. A Boolean proposition has no interval
width. Unsupported cases carry no geometric claim.

Build and replay

The frozen Release source passed 19/19 CTest groups. The updated Release
build passed 23/23 with optional FreeType experiments enabled. The independent
FreeType coordinate check reported zero mismatches in the checked outlines.
Both used Apple Clang 17.0.0 on macOS 26.5.2 arm64. A second build with Clang
22.1.8, AddressSanitizer and UndefinedBehaviorSanitizer passed 22/22 groups;
leak detection was disabled. A fresh source extraction passed the 22 default
groups with Python absent from the program path, then installed successfully.
A relocated CMake consumer reported a square area interval of [4, 4].

The root SHA256SUMS covers the delivered files. Input hashes are also listed
in evidence/natural-release/inputs-SHA256SUMS. Freeze hashes, fresh compiler
and CTest transcripts, benchmark and reader results are in that directory.
The package retains older evidence under its original names. Only the runs
identified above are counted here.
