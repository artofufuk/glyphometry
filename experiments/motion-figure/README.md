DejaVu contour correspondence figure

three-dot-motion.pdf shows the two assignments that minimize squared
translation at equal axis weights in the initial form of U+06BD, and the
strictly vertical assignment. Numerals are earlier contour indices. Each
panel has the same x and y scale. Its gray body and dot outlines are drawn
from the original line and quadratic controls in font units. Arrows connect
dot centers and are clipped at the square boundaries. They indicate
correspondence between releases, without implying actual animation or
the author's editing sequence.

The generator verifies the isotropic and directional weight packets, checks
the exact DejaVu file hashes, GIDs and normalized raw outline digests, and
reads each assignment and cost from those verified packets. The four
sensitivity counts include assignments meeting at breakpoint boundaries.
The three panels show a selection of these assignments. At zero horizontal
weight two additional minimizers have the same vertical cost.

The following commands build this optional macOS Core Graphics and Core Text
example from the source root. The deliverable PDF contains vector paths and
selectable text. Normal builds of the library and verifier have no drawing
framework dependency.

```sh
cmake -S experiments/motion-figure -B figure-build -DCMAKE_BUILD_TYPE=Release
cmake --build figure-build --target motion_figure
figure-build/motion_figure fixtures evidence/motion-release/weights/initial three-dot-motion.pdf
```

The source font licenses are in fixtures/historical. Regenerating the same
drawing can yield a different PDF file hash because Quartz records the
creation time. The page rendered identically on a second local build.
