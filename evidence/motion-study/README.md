Contour translations on font revisions

The question is whether a bijection of original contour records can explain
a revision using one translation per contour. The objective is the sum of
squared translation lengths in the input font units. Each contour has the
same weight. The proposed assignment, dual values and union of all optimal
edges are checked against both original outlines. Font size, angular appearance,
and the area of a mark are absent from this cost. The two families have
different units per em, so their raw squared costs are reported separately.

Fixed study and population

selection.md in experiments/motion-study pinned the selection before the
first motion result. Its SHA-256 is
609d29cbb0a3a486311978a719af63c55f889e64054eaf09eec0efead3c8cdcd.
The development case was a known historical DejaVu revision. The medial
form, lira and Ö and the first Bangers pair in each old fill status were
held out of development. These are related observations from existing
licensed families. The old lira and Ö results were already known from
previous work. The panel is not a blind sample of future font edits.

| Corpus | Matched pairs | Zero cost | Positive cost | Incompatible with the record model | Rejected proof | Unpaired left / right |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| DejaVu Sans 2.35 to 2.36 | 6241 | 6201 | 4 | 36 | 0 | 0 / 12 |
| Bangers 2.000 to 2.100 | 583 | 7 | 0 | 576 | 0 | 3 / 10 |

All 6212 certified outputs were replayed after re-extracting geometry from
the original fonts. No matched pair hit a reader or work stop in this run.
Out of 612 incompatible pairs, 594 had different directed-shape
multiplicities and 18 differed in their contour count. Their numerical
fields remain null. A nonempty contour must preserve its directed segment
degree and control records up to cyclic seam and translation. The empty
to empty case has the single empty matching and cost zero. The colorless
regularized fill is a separate proposition with an existing 0.5.0 record.

Observed positive and ambiguous cases

| Glyph in DejaVu Sans, 2048 UPM | Before / after GID | Minimum squared font units | Optimal correspondence |
| --- | ---: | ---: | --- |
| Lao U+0EB1 | 1599 / 1600 | 2 | Unique. Both contours translate (1, 0). |
| Lira U+20BA | 2959 / 2960 | 25 | Unique. One contour translates (0, -5). |
| Initial U+06BD | 6199 / 6211 | 4886250 | Two optima, seven edges in their union. |
| Medial U+06BD | 6200 / 6212 | 4886250 | Two optima, seven edges in their union. |

The initial and medial forms have four contours each. For each form the
independent enumerator tested 24 index permutations. Six preserve directed
geometry after translation and two minimize the objective. The body stays
fixed in both optima. The center and one of the flanks can exchange indices
with displacements (125, -1350) and (-125, -1350), with the other flank
moving (0, -1100). Either choice has the same cost.

The 0.5.0 study of the initial form supplied contour-index displacements
(0, 0), (0, -1600), (0, -1100), (0, -1100). This remains a feasible
representation with cost 4980000, exceeding the minimum by 93750. The
earlier component records identify the stored mark group and its placement.
Individual dot correspondence in that study followed a declared index
mapping. A least-motion correspondence has no access to author intent. Arbitrarily
combining edges from the two optimal bijections can violate the one-to-one
constraint. permutations.json includes every feasible permutation, all
translation vectors and exact costs, along with the unique lira result.

Two further naturally ambiguous DejaVu cases were U+1EC7 and U+1ED9. Both
had zero cost and interchangeable source contours 0 and 3. U+1EC7 is the
first tie in the frozen scan order and is included as an exploratory packet.
Ö had unique zero motion. The two equal-fill DejaVu pairs U+05E7 and U+FB47
were incompatible under the directed-record model. Bangers had 576
model-incompatible pairs, including all 423 differences recovered by the
earlier bounded spatial search. This experiment supplies geometric motions
on four changed DejaVu pairs. It adds no positive Bangers translation case.

Files and replay

summary.json has both historical 0.5.0 fill-decision stratifications, the
fixed cases, the first observed tie, font and inventory digests, and all
cohort totals. records.zip has one JSON line per frozen GID pair and its
complete bound wire when available. The eight panel invocations use only
two original font paths and two GIDs. Six packets were accepted in separate
verifier processes. Two inputs produced their recorded incompatibility and
no proof. SHA256SUMS covers this directory. generate.log and replay.log
give observed elapsed seconds from a single local Apple Silicon run under
concurrent build load. These timings include decoding and wire checks.
Both font licenses appear beside the distributed inputs in fixtures.

See experiments/motion-study/README.md for the offline native replay.
