# Filled measure certificate 1

The operands are two finite, closed, directed piecewise polynomial outlines in
one Cartesian coordinate frame and UPM. Their regularized nonzero filled sets
are A and B. Boundaries of the supported polynomial arcs have plane measure
zero. All statements below describe area integrals. Point contact, topology
and design intent are outside this contract.

The root box contains every control point of both inputs and hence every
Bézier trace by convexity. Outside it each winding is zero. An empty pair
uses the unit square. A zero-width or zero-height dimension is extended by
one coordinate unit. Open quadtree cell interiors are disjoint. The four
children cover their parent up to a finite union of line segments of zero
area. Children are ordered southwest, southeast, northwest, northeast.

At fixed dyadic depth the producer splits quadratic and cubic segments by
de Casteljau. For each resulting piece, the convex hull contains its curve,
endpoint chord, and straight-line homotopy between corresponding points on
them. If every hull misses the open cell, this homotopy preserves winding at
the cell center and at every point of the open cell. The cell is connected
and misses the input trace, so nonzero winding at the center characterizes
the entire open cell. The producer uses boxes for curved pieces. For a line
it additionally tests whether its supporting line separates the open cell.
A degenerate point has a zero-width box and is handled conservatively.
Cells where exclusion fails can remain uncertain. Winding is the sum of
oriented half-open ray crossings on the closed polygon of chords.

For a Boolean operation we enumerate all operand occupancies consistent with
the two leaf labels. A definitely full cell contributes area S and first
moments S times its center coordinates. A definitely empty cell contributes
zero. An uncertain cell with x extent [u,v] contributes area in [0,S] and
first x moment in [S min(0,u), S max(0,v)]. The y formula is identical.
Summation over the partition encloses the true integrals, including across
negative coordinates. Moment x means the integral of x, not the mechanical
moment about the x axis. The centroid coordinate interval uses all four
endpoints of moment interval divided by positive area interval. If the
area lower bound is zero, the centroid is unavailable.

The seven operations evaluate A, B, union, intersection, B minus A, A minus B
and exclusive-or on the operand occupancy bits. Overlap has multiplicity one.
A positive area lower bound for B minus A measures visible added material
relative to the supplied aligned reference. It does not recover the geometry
or source of a fused cedilla. A redrawn body can contribute to the same
quantity.

A preorder string encodes the entire partition. '#' has exactly four
children. Character '0' through '8' encodes 3a+b, where labels 0, 1 and 2
mean outside, inside and uncertain. Replay must consume the entire string
and independently validate every definite occupancy. Unknown labels can be
accepted without classification: their full spatial area is charged to the
bounds. Empty, duplicated, missing, reordered-incompatible or trailing nodes
cannot be used to tighten the measurements. Regions and signed aggregates
are recomputed from the leaves. Claimed rational endpoints must match them
exactly. Raw-area units are coordinate units squared, moments are coordinate
units cubed, centroids are coordinate units. No relative area or normalized
symmetric-difference ratio is reported.

Input coordinates have at most 128 bits in each numerator and denominator.
The curve split depth is at most 5 and the spatial depth at most 12. Each
subpiece control coordinate uses at most four input denominators and 15
dyadic factors. Cell coordinates are dyadic interpolations of just two root
extrema. Accumulated moments use the same fixed root denominators across all
cells, even with coprime input coordinates elsewhere. Thus degrees, input
bits, data dependencies and depths bound intermediate arithmetic. The
in-memory call rejects inputs outside its hard limits. Cell or work budget
exhaustion can return valid partial bounds by retaining uncertain cells.
Cancellation is cooperative. Arithmetic uses no floating point.

Producer and replay share coordinate types, the certificate data structure,
and Boost exact rational arithmetic. The verifier reconstructs subcurve
control hulls from the original polynomials, independently determines
winding and checks the spatial decomposition and all published integrals.
The certificate is bound to its input snapshot pair by the verification
envelope. It does not independently establish binary font decoding or
part-role metadata.

## Use

The core entry point is `measure_regions` in `glyphometry/measure.hpp`.
It reads immutable caller-owned outlines and returns owned results. Check the
optional certificate and the typed stop reason. Depth, cell and charged
piece-check limits can end refinement while retaining safe bounds. A
coordinate-bit or primitive-count limit, invalid closure, incompatible
frame, or cancellation returns no certificate. One work unit reserves the
cost of testing a single subpiece in a cell. Verified parent labels carry
into descendants. No global cache participates.

The optional executable accepts two schema-1 outline files in the same frame
and UPM. It hashes the exact input bytes and canonical outline geometry.
The report on standard error records the producer stop reason, consumed
budgets and the status before separate verification. From the source root:

```sh
build/glyphometry-measure fixtures/measure/body.json fixtures/measure/fused-cedilla.json --inputs > inputs.json
build/glyphometry-measure fixtures/measure/body.json fixtures/measure/fused-cedilla.json > proof.json
build/glyphometry-verify inputs.json proof.json
```

The controlled fixture is a rectangular body and a single closed outline
with a fused descender. The accepted added region is the rectangle from
(2,-2) to (4,0), area 4 and centroid (3,-1). Its signed first moments are
12 and -4. Removed area is zero. This measures the visible contribution of
the controlled modification. For an unknown source part or a redrawn body
the same Boolean measurement only describes the difference to the selected
reference.

`evidence/measure/` contains the exact snapshots, evidence and run output.
`filled-measures` and `filled-measure-replay` are the CTest targets. The
analytic tests cover a quadratic arch of area 4/3, a cubic arch of area
3/2, negative signed moments, holes and winding cancellation. Replay uses
Bernstein blossoms of the input coefficients, finite-chord clipping and a
vertical ray. It compares exact reconstructed area, moments and centroid
endpoints with the submitted payload. The generic verifier compares the
snapshot, transforms and source identity with the expected inputs. An
external source-file digest in a caller-supplied snapshot is an asserted
identity. Reading a font file to recreate the snapshot is a separate step.
