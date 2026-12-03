# Local vertical clearance on curved exteriors

`local_vertical_clearance(body, mark, limits)` measures the infimum of the bottom of the selected mark minus the top of the selected body at the same horizontal coordinate. Its domain is the intersection of the closed horizontal projections of the two regularized nonzero fills. A value is measured in the current frame's linear font units. A singleton common domain is admissible.

The exact polygon method continues to handle multiple exterior contours with strictly disjoint horizontal projections. The curved method handles one exterior per selection and any number of strictly contained traces. Both measures return the interval in `VerticalGapResult::bounds`. For the curved method, `result.certificate->curve` contains the exterior indices, common domain, signed interval and subdivision cover. The scalar `certificate->signed_gap` belongs to the polygon method.

## Establishing the exterior

A candidate exterior consists of lines, quadratic or cubic Bézier segments. The vertices at their joins, in traversal order, must form one strictly convex polygon with at least three vertices. For each chord, every nonincident vertex must lie strictly on the interior side. The orientation may be clockwise or counterclockwise.

Let C be the centroid of the first three vertices. C lies strictly inside the chord polygon. Each intermediate control of an arc from A to B must lie in the open angular sector bounded by the rays CA and CB, and on the chord AB or its exterior side. The controls' x coordinates must be weakly monotone from A to B. A piece with identical endpoint x coordinates must be a line. A nonvertical arc is strictly x-monotone on its open parameter interval. Its x derivative is a Bernstein combination of the signed consecutive x differences, at least one of which is nonzero.

The arc's open trace stays strictly inside its sector by the positive Bernstein weights. It cannot intersect another open arc, since the sectors have disjoint interiors. Each arc is injective and successive arcs share only their join. This gives a simple closed exterior. Straightening each arc to its chord, through their convex combinations at matching parameters, stays on or outside its supporting chord. Thus the winding at every point strictly inside the endpoint polygon equals the polygon winding, either +1 or −1.

Every control of every other selected contour must lie strictly inside every oriented exterior chord. Their Bézier hulls then lie strictly inside the chord polygon. Such traces may reverse winding, form holes, overlap, or cancel each other in the interior. They contribute zero winding outside the chord polygon and have positive separation from the exterior. A filled inner collar of the outer boundary survives, so every outer point belongs to the closure of the nonzero fill. No interior trace changes the upper or lower extent of any vertical section. Touching, coincident or protruding contours fail this class's inclusion test. An unproved exterior or nesting yields `unsupported_envelope` without a measurement.

## Bounding the same-x minimum

For each body exterior arc and each mark exterior arc, the root cell is the pair of full parameter intervals. A recorded split bisects the body or mark interval dyadically. The leaf cells together cover all parameter pairs. The producer uses exact de Casteljau subdivision. Each leaf intersects the actual x projections of its two subarcs using their x endpoints. An empty intersection contributes nothing.

For a nonempty intersection X, let [b₀,b₁] and [m₀,m₁] enclose the body and mark heights over X. The smallest and largest Bézier control ordinates bound each curved subarc. For lines, clipping to the endpoints of X gives the exact ordinate range. A vertical line contributes its greatest ordinate on the body side or its least ordinate on the mark side.

The leaf interval is [m₀ − b₁, m₁ − b₀]. Its lower endpoint bounds all eligible height differences in the cell, taking the indicated extreme on a vertical line. Its upper endpoint bounds the infimum because the midpoint of X, including a singleton X, occurs on both subarcs by continuity. The difference at that common x is at most m₁ − b₀. This argument also covers curved parameterizations whose same-x pair has irrational parameters. The upper endpoint need not be attained exactly.

Taking the minimum of all participating leaf lowers and the minimum of all participating leaf uppers encloses the global signed infimum. All exterior segment pairs participate, so this includes the lowest mark and highest body at every common x, including overhanging sections. Roots and children in the certificate are ordered body-major and low-parameter-first, respectively. The checker rebuilds the exterior from the supplied outlines and evaluates the dyadic subcurves from the original control points by their blossom. It recomputes both interval endpoints and the domain.

## Work and refinement

The producer refines the cell with the smallest lower bound and splits the subarc with the larger remaining ordinate uncertainty. `GapLimits::vertical_tolerance` is a rational linear-unit width, default 1/64. A zero tolerance requests exactness subject to the budgets. New control hulls are nested inside their parents, and new shared x ranges are subsets of the previous ones. At a vertical line the child containing the eligible endpoint preserves the extremum. Therefore larger budgets give nested intervals when they extend this deterministic sequence.

A full root cover is required before returning any bound. Thereafter a node or depth stop can return the current interval and certificate with the corresponding stop status. A pre-requested cancellation returns no value. Cancellation observed after completing the cover can return the certified interval with `cancelled`. Test the status as well as the optional interval. The node counter includes exterior predicates, root cells and both children of every split. The existing segment, rational width and maximum-depth ceilings also apply. The centroid uses only three original vertices, so its denominator growth is independent of contour length.

## Historical Ö example

In both bundled DejaVu Sans 2.35 and 2.36 snapshots at GID 152, selection [0,1] contains the counter and exterior of O. Dot [3] shares x from 510 to 713 with the body and dot [2] shares x from 901 to 1104. The O crests at (807,1520), outside both dot projections. The dots start at y=1667. Subtracting the global vertical extents gives 147, below either local minimum.

For this glyph the closest height occurs at the dot edge 94 units from the crest. On the left exterior quadratic the distance from the crest is 630t − (253/2)t², and on the right it is 628t − 126t². Both are strictly increasing for 0 ≤ t ≤ 1. At the solution of distance = 94 the signed gap equals 147 + (421/2)t². The native regression compares the certified gap against an independent 64-step rational bisection of these original equations, for both dots in both files, across four depth budgets. It also checks negative values, a singleton domain, quadratic and cubic caps, winding reversal, rejected containment and loss of a root under a tight budget.

```sh
cmake --build build --target natural_envelope_test
ctest --test-dir build -R '^natural_envelope$' --output-on-failure
```
