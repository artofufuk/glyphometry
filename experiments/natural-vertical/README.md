Natural DejaVu Ö

This experiment uses U+00D6 in the two distributed DejaVu Sans releases.
It reads the Ö outlines and partitions their contours according to the pinned
role manifest. Both files map U+00D6 to GID 152. The body is contours 0 and 1,
the right dot is contour 2 and the left dot is contour 3. The four selections
are computed in their own original design frame at 2048 units per em. The
experiment needs no reference to the separate capital O glyph.

The selected measure is the infimum, on the common closed x projection, of
the lowest filled point of the mark minus the highest filled point of the body
at that same x. Each depth gets its own certificate. Inputs, contour indices,
font SHA-256, common x projection, bounds, tolerance, status, node budget
and visits are recorded. Time is local telemetry. Inspect the signed interval
in font units. Raw-trace Euclidean distance is a separate measure.

```sh
build/glyphometry-natural-vertical fixtures vertical-run
build/glyphometry-verify vertical-run/2.36-left_dot-inputs.json vertical-run/2.36-left_dot-depth-24.json
```

Use a new output directory. The process replays each record in the independent
verifier library; the natural_vertical_section CTest replays all twenty files
again using the standalone verifier executable. The serialized input binds
the selected contours and their source file. The role names are declarations
in the hashed manifest.
