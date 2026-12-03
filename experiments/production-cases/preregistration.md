# Frozen production cases

Logged before testing a candidate on any case. The baseline is the frozen 0.5.0 build. The two Source Code Pro selections are withheld as a group from solver development. Open those outlines only after freezing the candidate and its defaults. The family previously appeared as a deliberately edited capital A in another pilot. Neither that character nor its earlier treatments is in the holdout here. Published earlier pilot observations informed the selection of development cases. This is a purpose-selected challenge set, not a prevalence sample.

| ID | Group / input | Selection and expectation before candidate execution |
| --- | --- | --- |
| djv-dots | Release revision, DejaVu Sans 2.35/2.36 | U+06BD initial form. The maintainers say the three dots were repositioned. Test whole raw fill and whether declared constituent translations reproduce all paths. |
| djv-qof | Release revision, same versions | U+05E7. The maintainer described a contour-direction correction. A direction change can affect nonzero fill. Test equality without assuming it. |
| djv-lira | Release revision, same versions | U+20BA. The changelog describes a vertical correction. Expect different fill in a common origin. |
| bangers-kra | Distributed versions, Bangers 2.000/2.100 | U+0138. An earlier independent point-membership check found a difference. Compare without submitting that point. |
| raleway-instance | External tool workflow | U+04A0 at wght=100. HarfBuzz subset/static instance vs. FontTools/Skia overlap removal. Expect equal fill for this polygon. |
| raleway-compiler | External tool workflow | Same Raleway selection, reconstructed UFO. Native fontc vs. separate Skia/FontTools path. Expect equal fill. Same source geometry as the instance row. |
| shantell-grid | External tool workflow | Shantell Sans 1.011, GID 917. Skia union vs. TrueType grid rounding. Earlier independent point witness predicts non-equality. Test automatic discovery without submitting the witness. |
| source-decompose | External tool workflow, reconstructed source | Source Sans 3 U+0130, default weight 200. Compile the same reconstructed component UFO with fontc 2.0.1, once with default components and once with component decomposition. Expect equal fill and a different binary component graph. |
| controlled-split | Constructed positive control | Raleway keep.ttf GID 1. In memory split the first line at its exact midpoint, rotate each contour start one segment, reverse the list of contours. Expect equal fill. |
| identical | Same-file control | Raleway keep.ttf GID 1 against itself. Expect equal fill. |
| holdout-h | Held-out distribution pair | Source Code Pro Regular, Adobe Illustrator 2027's bundled OTF/CFF and TTF versions. U+0048 has predominantly straight outlines and may agree. No identity assumption about the compilation sources. |
| holdout-o | Held-out distribution pair | Same two physical binaries, U+006F. Distinct curve encoding/rounding may yield different fill or remain unresolved. No assertion of equal geometry and no supplied witness. |

All rows use regularized nonzero fill in their respective local glyph frames with identical UPM on both sides. Read unhinted geometry. The comparison budget is the unmodified release default. Re-read the exact same files and selections for both executables. Record verifier replay for every exact decision. No known witness may seed the producer. Analyze limitations and groups for every row including unsupported/inconclusive. Keep costs separate from geometric conclusions. The production set does not contribute to measured gains on the separate frozen unresolved-glyph corpus.
