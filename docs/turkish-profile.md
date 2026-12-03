Turkish morphology profile 1

The profile is an inventory of 67 observations. It selects a single static cmap
glyph per character. The companion parts file binds the full font SHA-256, GID
and explicit contour indices. Non-whole roles must partition the glyph's
contours. Compound dot groups retain their original winding. Roles are manual
input and establish no font component ancestry. Source identity and transform
evidence are available through the separate component API.

The scalar extents bound the selected raw traces. Every segment lies in the
convex hull of its controls. A minimum is bounded below by the minimum control
coordinate and above by the minimum attained endpoint coordinate. Reverse the
inequalities for a maximum. A width or height is the difference of bounded
extrema. In the presence of a retraced or cancelled contour these trace extents
can differ from the ink extents. The profile names area measurements separately:
they use regularized nonzero fill on the selected contours in raw font units.

K1 measures each dot, the pair, and their relation to body width. Inner
spacing subtracts the rightmost x on the left trace from the leftmost x on
the right trace. K2 compares mark heights and attempts same-x upper-mark
clearance. K3 measures mark bases relative to the i dot base. These use the
design coordinate baseline. K4 measures visible filled area added relative
to c, C, s or S in the shared glyph-origin frame, including any body redraw.
Its depth ratio uses the depth below y=0 relative to p. The alternative
reference involving the o overshoot and general connection are pending.
K5 has no slope-corrected section solver. K6 includes the selected dot's
filled area over its trace bounding rectangle and the dotless/dotted stem
height ratio. A ratio requires a strictly positive denominator lower bound.

The operator budget is fixed by the versioned manifest. Wider intervals are
retained. An absent glyph, absent role, empty trace, unsupported envelope and
unresolved topology carry distinct statuses and null bounds. JSON and CSV
preserve those rows and measured zeroes. The profile rows record their
producer status. For stand-alone independently replayable area and clearance
evidence, use the measurement and verification interfaces.

Atkinson Hyperlegible Regular is the separate profile family in this run.
The published article's 287-family inventory, instancing parameters, TRK
shaping selections and full measurement pipeline are outside this replay.
No readability score or general typographic threshold is inferred.

With the independent verifier enabled, the profile verifies each direct area
measurement before emitting its row. The area_certificate index selects the
paired input and evidence documents in the report's area_certificates array.
The same ordinal is available in CSV. Derived ratios and trace extents retain
their own verification status. Profile and selection manifest byte hashes
appear on each row.
