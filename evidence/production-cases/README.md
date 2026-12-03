# Production and revision cases

At the frozen default budget, 0.5.0 and the candidate agreed on all twelve primary rows. Six were verified equal, four verified different, and two full Source Code Pro faces were unsupported for the selected glyphs because the reader excludes fonts carrying an SVG table. The eight development release/workflow rows comprise four true revisions and four external compiler or export workflows. Two additional rows are constructed and identical controls. The two unsupported rows are the preregistered held-out group.

After opening that group, a separate unhinted-outline diagnostic kept the same physical files and GIDs. H had verified equal fill in both engines. For o, only the candidate proved different fill. It found a point at (47406782055/536870912, 115) with winding +1 in the CFF snapshot and zero in the TrueType snapshot. The search examined four spatial cells, two rows and one winding query and charged 676 spatial work units, 1146 total. The frozen 0.5.0 standalone verifier independently accepted the candidate certificate. These two secondary rows supplement the original denominator of twelve. They do not expand the full-face reader's support.

| Case | 0.5.0 | Candidate | Candidate verifier | Work old / new | Fill time old / new, ms | Peak RSS old / new, MiB |
| --- | --- | --- | --- | ---: | ---: | ---: |
| [DejaVu initial U+06BD, revision](current/djv-dots/result.json) | different, winding | different, winding | accepted | 177 / 177 | 0.097 / 0.101 | 5.14 / 5.08 |
| [DejaVu Qof, revision](current/djv-qof/result.json) | equal, polygon | equal, polygon | accepted | 397 / 397 | 0.109 / 0.122 | 4.83 / 4.84 |
| [DejaVu lira, revision](current/djv-lira/result.json) | different, winding | different, winding | accepted | 180 / 180 | 0.114 / 0.122 | 4.69 / 4.73 |
| [Bangers kra, distribution revision](current/bangers-kra/result.json) | different, winding | different, winding | accepted | 433 / 433 | 0.542 / 0.236 | 2.75 / 2.78 |
| [Raleway static instance/union, workflow](current/raleway-instance/result.json) | equal, polygon | equal, polygon | accepted | 287 / 287 | 0.103 / 0.109 | 2.62 / 2.67 |
| [Raleway same UFO/two backends, workflow](current/raleway-compiler/result.json) | equal, polygon | equal, polygon | accepted | 287 / 287 | 0.103 / 0.107 | 2.61 / 2.66 |
| [Shantell grid rounding, workflow](current/shantell-grid/result.json) | different, winding | different, winding | accepted | 242 / 242 | 0.157 / 0.149 | 3.42 / 3.41 |
| [Source Sans İ decomposition, workflow](current/source-decompose/result.json) | equal, representation | equal, representation | accepted | 38 / 38 | 0.007 / 0.008 | 2.44 / 2.45 |
| [Raleway split/rotate/reorder, constructed](current/controlled-split/result.json) | equal, representation | equal, representation | accepted | 430 / 430 | 0.305 / 0.177 | 2.55 / 2.56 |
| [Raleway same file, control](current/identical/result.json) | equal, representation | equal, representation | accepted | 53 / 53 | 0.010 / 0.010 | 2.42 / 2.45 |
| [Source Code Pro H, held-out files](current/holdout-h/result.json) | unsupported | unsupported | no claim | 0 / 0 | unavailable / unavailable | 2.59 / 2.62 |
| [Source Code Pro o, held-out files](current/holdout-o/result.json) | unsupported | unsupported | no claim | 0 / 0 | unavailable / unavailable | 2.59 / 2.61 |
| [Source Code Pro H, secondary snapshots](current/snapshot-h/result.json) | equal, representation | equal, representation | accepted | 256 / 256 | 0.047 / 0.049 | 2.39 / 2.33 |
| [Source Code Pro o, secondary snapshots](current/snapshot-o/result.json) | inconclusive | different, winding | accepted | 470 / 1146 | 0.151 / 0.612 | 3.00 / 3.11 |

The time column measures the fill comparison alone. Each side ran in a fresh process. Peak RSS includes font reading, proof serialization/replay and any secondary measurement for that row. These one-run timings and process peaks are descriptive. Results include per-case verifier time, certificate size, limits, actual work and stop reason. Boolean fill decisions have no interval width.

| Additional numerical measurement | Symmetric-difference area interval, FU² | Width, FU² | Stop and verifier |
| --- | --- | --- | --- |
| Shantell rounding | [0, 10446797322081725/549755813888] | ≈19002.61 | Depth 5, verified in both versions |
| Source Code Pro o, direct | unavailable | unavailable | Both faces excluded at the adapter |
| Source Code Pro o, secondary outline-only | [0, 447525/4] | 111881.25 | Depth 5, verified in both versions |

Neither upper bound resolves a notion of visually acceptable distance. No tolerance was selected. Shantell's non-equality follows from a replayed winding witness even though the area interval contains zero. The common budgets for these measurements were 1365 cells and 1000000 work. Shantell used 421 cells / 131352 work, and the two o snapshots used 885 cells / 123168 work. The unsuccessful 0.5.0 search on those o snapshots stopped at unresolved curves after 470 charged units. The candidate's decision is exact for the supplied snapshots.

## Revision and compiler checks

- Three-dot placement. The 2.36 changelog identifies a change to the dots of U+06BD in initial and medial forms. This study evaluated the initial form. The raw glyphs differ at (174, −175); signed windings are 0 and −1. Contour 0, the declared body, retained every directed segment and control. Under the stated mapping, each of three square dot contours is unchanged after its own vertical translation. In contour order 1/2/3 these translations are −1600, −1100 and −1100 FU. The file stores the three-dot mark as one component in each release. Its origin moves from (99, 850) to (99, −250). The first dot has an additional −500 FU displacement relative to that origin. The other two keep their local positions. Four independent part-fill certificates accompany the raw proof. The runner separately checks exact directed records and a complete four-contour partition; role interpretation is assigned from the changelog and explicit selection. The output does not certify GSUB/GPOS or the color rendering. [Files and four constituent replays](current/djv-dots/), [Upstream change log](https://dejavu-fonts.github.io/NEWS.html)
- Qof, lira and kra. A direction correction in polygonal DejaVu Qof retains the filled set. The lira revision changes fill after a vertical shift. Bangers kra has a verified winding difference. Both Bangers releases are distributed binaries, and upstream design intent for that character is unknown. [Qof](current/djv-qof/result.json), [Lira](current/djv-lira/result.json), [Kra](current/bangers-kra/result.json)
- Static instance and compilation. Two Raleway output pairs each have one vs. two contours; both polygon fill equalities replay. They reuse the same Cyrillic source glyph and are correlated. In Source Sans İ, native fontc compiled the same reconstructed UFO with default components and with full decomposition. The former stores two references, the latter a simple glyph. The native verifier accepted equality of the flattened fills. The only selected explicit split/start rotation/contour permutation was a constructed control. No natural production frequency is inferred from it. [Source Sans component graph](current/source-decompose/result.json), [Input provenance and licenses](../../fixtures/production/PROVENANCE.md)

## Files and reproduction

[Paired results for every case](paired.json) include both sides' source and outline hashes, timings, budget/work, verdict/reason and the numerical measurements. Each directory under [old](old/) and [current](current/) contains result.json, the submitted selected outlines and each available proof. The two unsupported direct rows retain source hashes and GIDs with explicit reader stops. A fresh standalone 0.5.0 verifier process accepted all 35 available wires across both arms, including the new supplemental o witness. The directly unsupported inputs supply no geometric certificate.

[Preregistration](../../experiments/production-cases/preregistration.md), [Numerical measurement plan](../../experiments/production-cases/measure-plan.md), [Post-opening supplement decision](../../experiments/production-cases/holdout-supplement.md), [Native replay instructions](../../experiments/production-cases/README.md)
