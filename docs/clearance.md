# Clearance in a selected coordinate frame

Both measurements take a body and a mark as closed, continuous outlines in the same frame and UPM. Input coordinates are exact rationals. An input may contain constant segments and traces that cancel under nonzero winding. Empty selections produce an absent value. The caller can apply an explicit UPM conversion or affine transform with `verification::prepare` and measure the resulting outlines. Each call owns its working storage. Concurrent calls can read the same immutable inputs.

## Minimum Euclidean distance between raw traces

`raw_trace_distance_squared` encloses the minimum of the squared Euclidean distance between any point on any selected body segment and any point on any selected mark segment. Its unit is the square of the current coordinate unit. The result includes both endpoints of a rational interval. A square root is unnecessary when comparing with a nonnegative threshold, since the exact square of the threshold can be compared with the bounds.

Each segment pair starts with the full parameter square. Splitting bisects one coordinate at its exact midpoint. On any remaining rectangle, Bézier curves lie in the axis-aligned bounding boxes of their restricted controls. The squared distance between those boxes is a lower bound. For two line segments the algorithm instead takes the exact minimum using a crossing test and four endpoint projections. These formulas also admit a segment of zero length. The minimum across every current leaf yields the global lower bound. An upper bound is attained on the selected curves at two recorded parameters. The attaining pair remains valid when either point belongs to an interior or cancelled contour.

The queue orders lower bounds, breaks ties by insertion order and splits the curve whose box has the greater maximum side length. Fixed limits produce deterministic bounds and partitions. A node or depth stop can return a partially refined certificate. When the initial pair cover cannot fit, the value is absent. A cancellation during cover construction can also produce an absent value.

## Local vertical clearance

`local_vertical_clearance` computes the signed infimum of the bottom of the mark minus the top of the body at the same x, over their common closed x domain. The unit is the current coordinate unit. A negative value means some mark ordinate lies below the body's top at that x. The function returns `no_common_x` when the supported envelopes have disjoint domains or when disjoint control x ranges already prove the common domain empty.

The exact polygon method admits multiple exterior contours per selection. Every exterior must be a strictly convex, simple line polygon in either orientation. Exterior x projections within a selection must be pairwise disjoint. Every remaining contour must have all its controls strictly inside the halfplanes of one exterior. These traces may describe holes, nested fills, curves and cancellations. The strict containment test preserves a filled collar at every exterior edge. Consequently only the exterior polygons can attain the top or bottom of a section. A potential interior trace touching an exterior, a concave exterior, a collinear exterior vertex or a curved exterior returns `unsupported_envelope` under this method.

Across each pair of exterior polygons, the two envelope functions are piecewise affine. Their difference attains its minimum at a vertex x of either polygon or at a common-domain endpoint. Vertical sides admit closed interval endpoints and a single shared x is included. In the fixture with body vertices (0,0), (4,0), (4,4) and a mark spanning [0,1] by [3,4], the vertical clearance is 2 at x = 1. Subtracting the global extrema gives -1. The Euclidean distance squared is 2 because the closest point on the sloping body edge is (2,2).

A second method bounds the same signed infimum for x-monotone Bézier arcs outside a strictly convex chord polygon. Its certificate gives the common domain and reconstructible lower and upper bounds. The historical DejaVu Ö example, admission predicates and refinement proof appear in [Local vertical clearance on curved exteriors](natural-envelope.md).

## Region relation

`classify_convex_regions` handles one strictly convex polygon per input using exact oriented halfplanes and the separating axis theorem. Its values distinguish disjoint polygons, boundary contact with disjoint interiors, overlapping interiors, strict containment in either direction and equality. Containment sharing part of the boundary falls under `interiors_overlap`. Unsupported regions and exhausted budgets return `unknown`. This convenience classifier does not issue a topology certificate. A contained rectangle can have positive raw trace distance to its enclosing rectangle. A very close disjoint rectangle can have arbitrarily small positive distance. An exact zero trace distance also occurs for crossing or cancelled raw traces.

## Independent replay

Link `glyphometry::glyphometry` for the producer and `glyphometry::verifier` for the evidence interface. The public header `<glyphometry/gap_verifier.hpp>` provides `encode_raw_distance` and `encode_vertical_gap`. Pass the ordered input selection and its producer certificate. `verify_serialized` checks source/snapshot identity and the comparison frame, recomputes the measurements and returns a verdict. External font parsing remains a separate trust boundary.

For raw distance, the verifier consumes one complete prefix tree for each segment pair in contour-major order. Each `a` or `b` node requires exactly two children, and each `.` is one leaf. The checker computes each leaf's restricted controls directly from the original curve using the polar form, recomputes independent line or box distances, and evaluates the claimed attaining points. Extra roots, omitted leaves, trailing tokens, false endpoint bounds and invalid parameters fail replay. A verified interval can have nonzero width.

For the exact polygon vertical method, the verifier constructs convex hulls, checks the exterior traversal in either direction, and tests strict containment of controls for hidden contours. It minimizes the ordinate difference over every pair of exterior edges on their shared x interval. The affine difference is minimal at an endpoint. This computation gives an independent check of the producer's envelope events.

Run the published controlled examples from the source root after a default build.

```sh
ctest --test-dir build -R '^clearance$' --output-on-failure
build/glyphometry-verify evidence/deep/clearance/curve-inputs.json evidence/deep/clearance/curve-proof.json
build/glyphometry-verify evidence/deep/clearance/vertical-inputs.json evidence/deep/clearance/vertical-proof.json
```

To generate fresh evidence, run `build/gap_test /tmp/glyphometry-clearance`. The parabola fixture has x = 3t - 1 and y = x². Its distance squared to (0,-1) has minimum 1 at t = 1/3. `refinement.json` records the enclosing intervals, widths, visited nodes and independent replay verdicts for five work budgets. The two-dot fixture uses a rectangular body with a counter and two rectangular marks at different heights. The joint local vertical clearance is 3.

## Resource limits

`GapLimits` caps segments, input bit width, intermediate bit width, work, depth and the requested interval width. Use `squared_tolerance` for raw squared distance and `vertical_tolerance` for signed linear clearance. A stop token supports cancellation. The hard ceilings are 16,384 input segments, 131,072 work units, depth 60 and 512 bits per input numerator or denominator. Defaults are smaller. Each node and every polygon predicate uses the work budget. Certificate partition storage takes one opcode per visited cell plus a bounded witness and two rational endpoints.

A conservative gate reserves 256(B + d + 8) intermediate bits, where B is the maximum checked input and threshold width and d is the allowed depth. A restricted cubic control is a convex combination with a common dyadic weight denominator of at most 2^(3d), involving at most four original denominators per coordinate. Thus its coordinate bits are bounded by 5B + 3d + a small constant. Box distances use coordinate differences and sums of two squares. Line projections, intersections and affine envelope evaluations have bounded expression length on original controls. Line-line pairs are solved on the root pair. This gate can return `bit_limit` before refinement on an input that could fit with a sharper estimate.

The checker independently limits serialized bytes, integer and parameter widths, segments, partition tokens, depth, visits and elapsed time. Invalid, cancelled and unsupported inputs carry no fabricated scalar value.
