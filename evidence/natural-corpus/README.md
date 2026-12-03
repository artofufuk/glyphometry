# Bangers and regression comparisons

The release comparison resolved the 423 previously inconclusive Bangers glyph pairs. Each received a rational interior point with opposite nonzero-fill membership. The standalone 0.5.0 verifier accepted all 576 Bangers difference certificates, including the 153 already known. All 7 earlier equalities persisted. The two files also have 3 unpaired left glyphs, 10 unpaired right glyphs, 1 added mapping and 2 removed mappings.

| Corpus | Paired glyphs | Old equal / different / inconclusive | New equal / different / inconclusive | Candidate difference certificates accepted by frozen verifier |
|---|---:|---:|---:|---:|
| Bangers 2.000 → 2.100 | 583 | 7 / 153 / 423 | 7 / 576 / 0 | 576 / 576 |
| DejaVu Sans 2.35 → 2.36 | 6,241 | 6,203 / 37 / 1 | 6,203 / 37 / 1 | 37 / 37 |
| Fira Sans controlled holdout | 7 | 4 / 3 / 0 | 4 / 3 / 0 | 3 / 3 |
| Atkinson regular self-comparison | 369 | 369 / 0 / 0 | 369 / 0 / 0 | 0 claims |

All 7,200 original pairs appear in the row archive. Both arms replayed every equality using a representation or polygon-fill certificate. The DejaVu medium shade U+2592 pair (3689 / 3690) still reached the polygon pair budget. Mapping changes, unpaired GIDs, glyph names and matching rules were checked against the frozen inventories.

## Why the previous search stopped

On the 423 Bangers pairs, 0.5.0 exhausted 1 to 10 sparse candidate points per pair, including contour control-box centers and selected extremal midpoints. A separate reconstruction tested all 1,072 points. At 1,065 points the two nonzero-membership classifications agreed. Seven queries remained ambiguous on six glyph pairs. All proposed Cartesian coordinate grids exceeded the 100-cell admission rule, spanning 450 to 52,658 cells. The representation-only API found no equality proof for any of the 423. The whole-comparison work and segment limits stopped zero rows. All inputs were supported. These diagnostic counts overlap by construction.

The frozen panel includes 15 evenly spaced old segment/work ranks among the 417 fully classified rows, plus all six rows containing ambiguous queries. Old and new outcomes on each of the 21 were respectively inconclusive and different. All 21 spatial witnesses passed frozen replay. For example, the plus glyph (494 / 505) had six old sparse points, including one ambiguous point, and a proposed 10,248-cell grid. The new point (16271893/262144, 313) has independently recomputed windings (−1, 0). The solver used 1,077 charged units including 394 in spatial search.

## Resource controls

Each arm uses the same ordered font and GID pairs, common deterministic work limit, coordinate limits and segment limit. Spatial search uses up to 256 candidate cells, depth 16 and 31 strips. The comparison wall deadline was disabled. The original grid-only control changes one constant in an out-of-tree copy of the verified frozen geometry translation unit. Its higher admission threshold makes every grid on this cohort eligible. Within an admitted grid the old candidate order, membership classifier and charge accounting are preserved.

| Cohort and setting | Old different | New different | Old charged units | New charged units |
|---|---:|---:|---:|---:|
| 423 survivors, new spatial disabled, 2,000,000 units / 256 segments | 0 | 0 | 509,594 | 509,594 |
| 423 survivors, 8,192 units / 256 segments | 0 | 423 | 509,594 | 747,761 |
| 423 survivors, 4,000,000 units / 512 segments | 0 | 423 | 509,594 | 747,761 |
| 423 survivors, old grid admission 65,536, 8,192 units / 256 segments | 113 | 423 | 2,911,600 | 747,761 |
| 21 representatives, same enlarged old grid and 8,192-unit cap | 8 | 21 | 124,236 | 36,103 |

The released old search left unused work on every survivor. The new fallback consumed 238,167 additional charged units across the 423. Every pair resolved by the new search fit within 3,944 total units. Opening the old grid alone resolved 113 pairs. The spatial method spent fewer or equal charged units than this grid control on 391 of 423 pairs, including all 310 where only the spatial method produced a proof. On 32 pairs the successful grid search spent less. These counts measure the implementations' charged operations. The machine cost of one charge varies with the operation and rational sizes.

## Time and memory

Single Release runs used AppleClang 17 and Boost 1.92 on macOS arm64. The comparison column times the library call after decoding. The replay column includes certificate creation, wire logging for differences and independent in-process verification. Elapsed time includes fixture and scan parsing, rows, logging and final JSON serialization. Each executable/arm started in a new process. High-water RSS includes retained rows and output serialization. Individual row RSS readings are cumulative high-water measurements within that process. Execution order and concurrent machine activity affect these timings.

| Corpus | Compare ms old / new | Proof and replay ms old / new | Whole process ms old / new | Peak RSS bytes old / new |
|---|---:|---:|---:|---:|
| Bangers | 224.3 / 408.4 | 107.5 / 460.6 | 435.2 / 989.6 | 8,257,536 / 9,469,952 |
| DejaVu Sans | 59.1 / 34.7 | 2,987.0 / 1,894.6 | 3,592.6 / 2,268.6 | 35,127,296 / 37,994,496 |
| Fira Sans | 0.44 / 0.32 | 2.83 / 2.08 | 5.03 / 3.54 | 3,620,864 / 3,604,480 |
| Atkinson | 3.39 / 1.99 | 187.9 / 116.5 | 234.4 / 140.1 | 6,471,680 / 6,078,464 |

## Reading and replaying the evidence

- `panel.json` and `protocol.json` pin the preselected identities, source and report hashes, settings, and sampling rule. `diagnosis.json` records the frozen-method reconstruction by GID. `panel-results.json` contains the old and new methods, costs, reasons, witnesses and verifier outcomes for the 21 selected rows.
- `summary.json` aggregates nine paired comparisons. `paired-rows.zip` retains all rows and both algorithms' outputs, including total work, per-pair comparison and proof/replay time, spatial subdivisions, candidate witnesses/cells, raw snapshot hashes and verifier outcomes. Binary propositions have a null measurement width. The new proof certifies the mathematical point's opposite fill memberships. The recorded open cell describes the search that found it.
- `difference-replay.zip` contains the exact 616 original candidate difference certificates, expected inputs independently recreated by the frozen reader, and a standalone 0.5.0 verifier verdict for each. Proof bytes are the candidate bytes given to the frozen process. The frozen reader obtains GIDs and mappings from the pinned inventory and rebuilds raw outlines from each font with its expected SHA-256. In addition to cross-version replay, all candidate proofs were independently verified inside each candidate benchmark process, including ablation arms.
- From an extracted proof directory, run `glyphometry-verify bangers/494-505.inputs.json bangers/494-505.proof.json` for the plus example. The per-corpus `verdicts.tsv` files list the exact pair IDs and the result from the standalone binary. Full regeneration commands are in `experiments/natural-corpus/README.md`.
