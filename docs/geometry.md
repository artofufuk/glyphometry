# geometry

an outline holds closed, directed cycles of line, quadratic and cubic bézier
segments with rational controls. a regularized nonzero fill is the closure of
the off-trace points with nonzero winding. a contour can contribute to a raw
trace measurement even when its winding cancels. comparisons require a common
coordinate frame and positive units per em (upm). apply an explicit upm
conversion or affine transform before comparing differently prepared inputs.
`compare_ink` performs its own exact conversion to the left upm.

## inputs and component evidence

the file reader accepts one uncompressed sfnt of up to 128 mebibytes with
upm from 16 to 16,384. the static interface expands truetype outlines
and a subset of non-cid cff1 type 2 outlines with a upm-compatible
font matrix. [variablefont](variable.md) reads variable truetype outlines.
both readers support attachment between stored points. layered color, bitmap, cff2 and
legacy cff composite `endchar` are unsupported.
for a version zero [svg table](https://learn.microsoft.com/en-us/typography/opentype/spec/svg)
the reader checks the document list, offsets and ordered glyph ranges.
it rejects individual glyphs in those ranges and leaves other outlines
available. it never opens the svg documents.
truetype expansion allows 4,096 glyph visits including the root, 32 child
levels and 200,000 stored points. cff expansion limits each glyph to 32,768
segments, 100,000 operations and ten nested subroutine calls.

the public character inventory contains unicode scalar values. a format 13
many-to-one group may span the utf-16 surrogate range in a last-resort font.
the reader checks the group order and glyph id, then emits the scalar values
on either side. a surrogate code point alone has no inventory entry.
[opentype format 13](https://learn.microsoft.com/en-us/typography/opentype/spec/cmap#format-13-many-to-one-range-mappings)

coordinates are unhinted design units, x right and y up, relative to the
horizontal glyph origin. truetype applies `F2DOT14` component matrices and
explicit xy operands to unshifted child coordinates. an unspecified offset
mode uses unscaled offsets. for a point attachment the reader aligns the
transformed child point with a point in the preceding components of the
same parent. stored indices include off-curve controls and isolated points.
implied midpoints have no index. references outside the stored points,
including phantom points, are unsupported. the root applies the horizontal shift
`hmtx.lsb - glyf.xMin` once. the last child flagged `USE_MY_METRICS`
supplies the effective origin shift recursively. for a metrics-supplying
component, the reader requires a positive diagonal linear map. in the
coordinate fixture a composite and its flat counterpart both start at
(25,50). applying the offset without the root correction gave (110,50).
the separate reader experiment compares decoded coordinates and inventories.
[reader experiment](experiments.md#font-reader-and-fill-comparison), [opentype glyf](https://learn.microsoft.com/en-us/typography/opentype/spec/glyf), [freetype glyph retrieval](https://freetype.org/freetype2/docs/reference/ft2-glyph_retrieval.html), [freetype outline processing](https://freetype.org/freetype2/docs/reference/ft2-outline_processing.html).

`Font::sourced_outline` records the file hash, gid, cmap mappings, reliable
stored name and component graph. each component has an ordinal path, raw
flags, local and accumulated transforms, and a half-open contour range.
xy components record `encoded_offset`. point attachments record both
indices in `attachment`. the explanation command exports the corresponding
`encoded_xy` or `encoded_points` pair. in stored opentype coefficient order the map is
`(xx*x + yx*y + dx, xy*x + yy*y + dy)`. empty instances have empty ranges.
a selection can use the deepest component whose full range it covers. shared
stored source requires the same file digest and referenced gid. cff1 and
fused outlines can supply geometry without a mark ancestry record.

`host_snapshot` validates closure, graph order, child coverage and transform
composition. it permits up to 4,096 contours, 32,768 segments, 4,096
component instances, 32 path levels and 512 bits per rational numerator or
denominator. geometry has a canonical snapshot digest. a host attests its
own source references and upstream selection. script, language, features,
axis coordinates and roles are declarations. shaping and instancing require
their own validation.

a role manifest binds both source digests, gids and ordered selections for
body, mark, left dot or right dot. the producer compares the whole fill,
each part in its raw frame, and each part after the supplied translation.
a whole-glyph attribution requires a disjoint, complete partition on both
sides. `only_mark_translation` requires a proved whole-fill difference,
identical directed body records, identical directed mark records after their
submitted moves, and at least one nonzero move. the difference of right and
left moves gives the relative change in spacing. `only_body_change` requires
both body and whole-fill differences, identical mark records and zero mark
moves. independent fill equality of individual parts can lose cancellation
information where they overlap, hence the directed checks.

for complete stored instances with invertible poses, the producer can undo
each pose and compare the local records. with full coverage, a proved whole
difference and unchanged directed body, `only_mark_source_shape` requires
unchanged mark poses, at least one local fill difference, and either identical
directed records or a proved local difference for every remaining mark.
`only_mark_component_transform` requires identical local records for every
mark and at least one changed pose. partial selections, resegmentation or a
singular pose can leave public explanations partial. experimental role
controls can test further claims against separately supplied assignments.

the independent verifier takes expected snapshots and a serialized proof.
it binds source and snapshot identities, upm and transforms and checks the
specific geometric claim against the supplied coordinates. producer and
checker share the wire format, coordinate types and boost rational
arithmetic. admitting a caller-supplied font hash leaves decoding and role
assignment within the caller's trust boundary. a producer result retains
`not_run` until a verifier runs.

## representation equivalence

`compare_representation` pairs contours and supplies rational interval
records covering every original segment on both sides exactly once. each
piece checks the vector polynomial identity
`L(a + (b-a)t) = R(c + (d-c)t)` for all t in [0,1].
intervals cover each cyclic parameter domain without gaps or repeated
interiors. left parameters advance. right parameters have one common
direction across the entire outline. winding therefore agrees everywhere
off the trace up to one global sign, including holes and coincident
segments. independently reversing a single nested contour can fill a hole.

the search starts at a shared original knot, trims intervals by de casteljau
and compares power coefficients. if the first nonzero order is k, a common
nonzero coordinate gives the candidate ratio `s^k = P[k]/Q[k]`. exact
integer roots of numerator and denominator must yield positive rational s.
both coordinates and all orders must then satisfy `P(t) = Q(s*t)`.
when both sides contain a run of constant segments at the same point, the
search pairs their common prefix. it divides the last segment on the shorter
side into positive rational intervals to cover the remaining records on the
longer side. every record on both sides appears in the certificate. each
accepted step consumes the remainder of at least one segment. this admits stationary
starts, exact rational subdivision, degree elevation and compatible merges.
collinear controls alone can encode retracing or nonuniform speed. missing
shared knots, a constant run on only one side, non-affine reparametrizations and
ambiguous contour pairings can leave the search inconclusive. the verifier
checks the submitted bijection, coverage and polynomial identities
independently of their discovery.

`compare_region` also admits exact primitive-chain and polygon-slab
certificates and winding witnesses. identical admitted records pass before
the expensive fill-search segment gate. default comparison limits are
4,096 contours and 32,768 segments per outline, 512 input bits, 131,072
intermediate bits, 65,536 proof pieces and 2,000,000 charged work units.
representation arithmetic checks constructed rationals against the bit
limit. work units count algorithm visits and operations. multiprecision
limb costs and elapsed time are separate. cancellation and a positive
cooperative deadline can interrupt the search.

## spatial witnesses

for unresolved eligible curves, `compare` and `compare_region` can examine
horizontal strips after the old candidate search and representation search.
the old search includes selected box centers and extrema and the midpoint
grid when it fits in 100 cells. equal answers at all sampled points leave
the rest of the plane undetermined.

the fallback interleaves dyadic global strip centers with centers derived
from individual control hulls. for each strip it projects possible trace
intersections to closed x intervals. lines are clipped exactly. bézier
subdivision retains a conservative interval for each remaining control
hull. merging touching and overlapping intervals leaves open gaps whose
product with the strip interior misses both traces. winding is constant
throughout each such rectangle. for a subpiece entirely to the right of
the query, the signed contribution is the indicator of its end above the
ray minus that of its start above the ray. these terms telescope through
subdivision. subtracting each merged group's contributions from the left
exterior winding yields both windings in the next gap.

when exactly one winding vanishes, the producer rechecks the rational
midpoint against both original outlines. the separate
`winding-difference-v1` verifier certifies the off-boundary point with
different nonzero membership. the optional rectangle describes the search.
small or missed differences stay inconclusive without a proof.

the expensive fill search defaults to 256 segments per input. spatial
defaults are 31 strips, 256 cells and depth 16 with a hard ceiling of 24,
at most 8,192 blockers per strip and a shared comparison budget. the fill
preflight allows `128B + 1024` intermediate bits for operand width `B`.
for component bit lengths `u` and `v`, a reduced product or quotient needs at
most `u+v` bits and a sum at most `u+v+1`. for line sweeps this gives bounds of
`2B+1` for direction coordinates, `8B+5` for cross products, `16B+10` for
intersection parameters, `38B+28` for between-event heights and `90B+80` for
between-edge midpoints. a restricted cubic coordinate involves at most
four original denominators and 72 dyadic bits at depth 24. exact strip
clipping of a line uses a ratio of coordinate differences.
the scan records strips, cells, deepest
subdivision, unresolved blockers, point queries, work and stopping reason.

## area and moments

`measure_regions(A,B)` encloses area, first moments and centroid coordinates
for each operand, union, intersection, `B` minus `A`, `A` minus `B` and symmetric
difference. each point of the fill counts once. the root box encloses all
controls, with a unit square for two empty drawings and a one-unit extension
for a degenerate axis. quadtree cells cover it up to zero-area edges.

a subcurve, its endpoint chord and the straightening homotopy between
corresponding points lie in the convex hull of its controls. when the hulls miss
an open cell, the resulting closed chord chain has the same winding at its
center as the original outline. that winding applies throughout the cell.
exact line separation and dyadic bézier hulls yield definite or uncertain
operand occupancies. the verifier rebuilds the restrictions by blossoms and
performs its own winding tests.

a full cell of area `S` contributes `S` and its center times `S` to the two first
moments. an empty cell contributes zero. an uncertain boolean occupancy
contributes area `[0,S]`. its smallest possible x moment is the integral
of x over the part of the cell where x is negative. its largest possible
x moment is the integral over the positive part. for example, an unknown
cell spanning x from -2 to 2 and y from -1 to 1 contributes an x moment
between -4 and 4. these endpoints are attained by the left and right halves.
the same construction applies to y. if the area lower bound is positive,
the centroid lies in both the interval obtained by dividing moment by area
and the root box. units are linear for centroids, squared for area and
cubed for first moments.

the verifier replays `dyadic-hull-chords-v2` by integrating the coordinate
and its absolute value independently. it also accepts archived
`dyadic-hull-chords-v1` records under their original cell-extrema rule.

each preorder partition node has either four children in southwest,
southeast, northwest, northeast order or two leaf occupancy labels.
the verifier consumes the complete tree and recomputes all endpoints.
uncertain leaves charge their full possible contribution. depth, cell or
work limits can leave wider valid intervals. cancellation or invalid input
can leave no certificate. hard ceilings include 128 input bits, subdivision
depth 5 for curves and 12 for cells, 65,533 cells and 4,000,000 work units.

for the controlled fused cedilla, added material relative to the supplied
body is [2,4] by [-2,0], with area 4, centroid (3,-1) and first moments
12 and -4. the same operation on a redrawn body can include parts of the
redraw. original mark provenance requires other evidence. a small area
upper bound allows a small difference.

exact winding moments

`winding_moments(O)` returns the integrals of `w`, `wx`, `wy`, `wx²`, `wxy`
and `wy²` over the plane, where `w` is the winding number of `O`. green's
theorem turns each one into a contour integral,

    A   = 1/2 ∮ (x dy - y dx)     Ixx = 1/3 ∮ x³ dy
    Mx  = 1/2 ∮ x² dy             Ixy = 1/2 ∮ x² y dy
    My  = -1/2 ∮ y² dx            Iyy = -1/3 ∮ y³ dx

on a bézier segment of degree `n ≤ 3` the coordinates are polynomials in `t`
with power coefficients `c_k = C(n,k) Σ_i (-1)^(k-i) C(k,i) P_i`. each
integrand is then a polynomial of degree at most `4n - 1`, integrated over
[0,1] in rationals with no rounding or subdivision. counterclockwise
contours count positively and overlaps count once per winding.

the values equal the fill measures when every winding is 0 or one fixed
sign `s`, as in an outline without overlapping contours. then the fill area
is `sA`, and the interval from `measure_regions` must contain it. the
central second moments `Ixx - Mx²/A`, `Iyy - My²/A` and `Ixy - Mx My/A`
give the inertia tensor about the centroid, whose eigenvectors are the
principal axes of the glyph. translation by `(a,b)` follows the parallel axis
rule, for example `Ixy + b Mx + a My + ab A`, and the tests check it exactly.
for dejavu sans 2.35 gid 152 the function reproduces the pinned fill
area 10417531/12 with opposite sign, because the filled contours run clockwise.

exact fill measures

winding moments count a point once per winding, so two nested contours with
the same direction count their common part twice. `fill_moments(O)` returns
the exact area, first and second moments of the nonzero fill itself, for
any orientation and any winding values, once it proves that the contours
form a nesting forest of disjoint simple closed curves.

the proof works in rationals with halving by de casteljau. a piece is
injective when the origin lies outside the convex hull of its hodograph
controls, since its projection on some direction is then strictly
monotone. each segment is halved until its pieces are injective. two pieces
that share no joint are disjoint when the bounding boxes of some
subdivisions are strictly apart. at a joint `P` each piece lies in the cone
at `P` spanned by its controls. a line through `P` that holds one cone in a
closed half plane, touching only along one of its own rays, and the other
cone in the open half plane leaves `P` as the only common point. a piece
pair is split until every subpair is settled or the depth limit is reached.
contours that cross, touch or form a cusp at a joint stop with
`contours_meet`, `not_simple` or `depth_limit`. a stop never claims a value.

for disjoint simple contours `c` and `d`, `c` lies inside `d` exactly when
the winding of `d` at the first point of `c` is nonzero. the face just
inside `c` has winding `o_c + Σ o_d` over the contours `d` that contain
`c`, where `o` is the sign of the signed area. the face is the disk of `c`
minus the disks of its children, so the fill is

    F = Σ_{w_c ≠ 0} ( o_c W(c) - Σ_{k child of c} o_k W(k) )

with `W` the winding moments of one contour. a square of side 4 holding a
square of side 2 in the same direction has winding moments area 20 and
fill area 16, and the cell measure of `measure_regions` agrees at 16. for
dejavu sans 2.35 gid 152 the faces have windings 0, -1, -1 and -1, and the
fill area is 10417531/12.

## trace distance

`raw_trace_distance_squared` encloses the minimum squared euclidean distance
between any selected raw body and mark trace points. all segment pairs
participate, including interior, constant and cancelled traces. each pair
starts with its full parameter square. dyadic splits on either parameter
give a cover. box distance for restricted bézier controls bounds each leaf
from below. for two lines the algorithm solves segment intersection and
endpoint projections directly. two actual curve parameters witness an
upper bound. replay checks every tree, reconstructs restricted controls
from the original curves and evaluates the two points. a missing root,
one-sided split, trailing leaf or false endpoint invalidates the proof.

a rectangle strictly inside another can have positive trace distance.
crossing and cancelled traces can give zero. the separate
`classify_convex_regions` uses oriented halfplanes and separating axes on
single strictly convex polygons to distinguish disjoint, touching,
interior overlap, strict containment and equality. it returns unknown
outside its supported inputs or budget and issues no topology certificate.

## local vertical clearance

for the closed horizontal projections of the selected filled body and mark,
let `D` be their intersection. at `x` in `D`, let `U(x)` be the body's largest
ordinate and `L(x)` the mark's smallest. the signed vertical clearance is
`inf { L(x) - U(x) : x in D }` in linear coordinate units. a singleton `D`
is valid. empty selections, a proved disjoint domain and an unsupported
envelope have distinct statuses.

the polygon method admits strictly convex simple line exteriors with
pairwise disjoint x projections within each selection. each other contour
must have all controls strictly inside a single exterior's halfplanes.
exterior sections are piecewise affine, so the minimum lies at a domain
endpoint or a vertex x. vertical edges include their endpoints. replay
checks convex traversal against hulls and minimizes over each edge pair.
for a triangular body with vertices (0,0), (4,0), (4,4) and a mark [0,1] by
[3,4], the common-x minimum is 2 at x=1. the global box-height difference
is -1. the squared euclidean trace distance is 2 at a different body point.

the curved method accepts one exterior per selection. its join vertices
must traverse a strictly convex chord polygon. every nonincident vertex
lies strictly on the interior side of each chord. take `C` as the centroid
of the first three vertices. each intermediate control between endpoints `A`
and `B` must lie strictly between rays `CA` and `CB`, on the chord `AB` or its
exterior side, with control x coordinates weakly monotone along the arc.
vertical arcs must be lines. the derivative of x on a nonvertical arc is
a positive bernstein combination of signed successive x differences with
at least one strict difference, so the arc is injective. positive weights
keep open traces in disjoint open sectors. straightening arcs to their
chords stays outside the chord polygon's interior and preserves its winding
there. this proves a simple exterior. strict containment of every other
contour's controls inside every exterior chord leaves a filled collar at
the exterior. interior holes and cancellations cannot alter the extreme
ordinates. touching contours, protruding controls or a failed sector test
can give `unsupported_envelope`.

each leaf of the full exterior segment-pair cover intersects the two
subarcs' true closed x ranges using their endpoints. skip empty
intersections. on a common range `X`, control ordinates enclose body heights
in [b0,b1] and mark heights in [m0,m1]. lines are clipped to `X`. a vertical
body line uses its greatest ordinate and a vertical mark its least. all
eligible differences are at least `m0-b1`. the midpoint of `X` occurs on
both arcs by continuity, including at a singleton or an irrational curve
parameter. its difference is at most `m1-b0`. taking the minimum of the
lowers and the minimum of the uppers over the cover therefore encloses the
global infimum. replay checks the exterior predicates, domain, complete
pair trees and both bounds using blossoms on the original controls.

refinement selects the lowest lower bound and splits the subarc with the
larger height uncertainty. nested hulls and common x ranges give nested
intervals along the same deterministic refinement. a complete root cover
is required. later depth, node or cancellation stops can retain a certified
interval. gap hard ceilings are 16,384 segments, 131,072 visits, depth 60
and 512 input bits. the conservative intermediate gate reserves
`256(B+d+8)` bits for maximum operand width `B` and dyadic depth `d`. a cubic
restriction uses at most four original denominators and `3d` dyadic bits.
default tolerance is 1/64 for linear vertical clearance and 1 for squared
trace distance.

in dejavu sans 2.35 and 2.36, the `Ö` manifest at gid 152 selects its own
body and counter [0,1], left dot [3] and right dot [2] at 2,048 upm.
the common x domains are [510,713] and [901,1104]. the body's crest (807,1520) falls outside
both, and the dots start at y=1667. the vertical box difference is 147.
the left and right local minima are approximately 151.99 and 152.02.
in the analytic control, horizontal distance 94 from the crest satisfies
`630t - (253/2)t² = 94` on the left or `628t - 126t² = 94` on the right.
each side has one root in [0,1], and clearance there is
`147 + (421/2)t²`. these equations allow independent rational bisection.
at depth 16 both certified widths fell below 0.008 units, meeting the
requested width before the depth 24 run could refine further.
[dejavu proof packets](../evidence/natural-vertical/).

## where the clearance is smallest

`local_vertical_clearance_location` returns the signed clearance and a sorted
union of closed x intervals containing every position that attains it. on the
supported polygons this union is exact. the gap is affine between consecutive
vertex abscissae. a minimum at both ends of such a span includes the full span.
separated ties remain separate, even when the common domain is disconnected.

on supported curved exteriors the union is an outer bound. each leaf has a
common horizontal projection, a lower gap bound and an upper gap bound. let
`u` be the smallest upper bound over all leaves. at a true minimizing position
at least one leaf contains points of the two envelopes attaining the minimum.
its lower bound cannot exceed `u`. retaining the closed projections of all
such candidates and merging overlaps covers every minimizer. retaining equality
in this test preserves ties. extra positions and even extra components may
remain until the tree is refined. `verification::verify_clearance_location`
returns the effective body and mark, signed gap bounds and x intervals after
reconstructing the bounds and canonical interval union from the recorded partition.

the optional x tolerance is a maximum width per connected interval in font
units. after scalar refinement, eligible leaves in intervals wider than the
target can be split further. tighter height and location targets can require
different numbers of visits. the returned location status and
`x_tolerance_met` report the outcome. an exact flat minimum can be wider
than the requested target. a depth or node limit after a complete cover
leaves a valid enclosure. before a complete cover exists there is no claim.

`glyphometry-verify --clearance-change` checks two location proofs in a common
frame and upm. given height bounds `[a,b]` before and `[c,d]` after, the
signed change lies in `[c-b,d-a]`. a strictly positive or negative interval
establishes direction. an exact zero proves unchanged clearance. identical
effective body and mark records also prove zero, including when their
individual height bounds have positive width. a wider interval containing
zero leaves the direction indeterminate. these statements concern the two
selected outlines. the reader and role manifest supply their identities.

## common horizontal translation of two marks

`paired_clearance` maximizes the smaller signed vertical clearance as two
marks move together by a horizontal displacement d in a closed interval.
positive d moves both marks right. their individual heights and mutual
spacing stay fixed. the query also supplies a threshold h. the result
encloses the maximizing displacement, its clearance and the full set of
displacements with clearance at least h. the latter has a guaranteed inner
interval and a possible outer interval. a missing inner interval makes no
existence claim. a missing outer interval proves emptiness.

each mark must be a single axis-aligned rectangle. in each mark's entire
swept horizontal span, the body must expose one upper arc that rises under
the left mark and falls under the right. the span lies strictly inside the
arc's horizontal domain. ordered control coordinates and distinct endpoints
imply strict monotonicity inside the parameter interval. every other arc's
control hull must project outside the span or stay strictly below the cap
there. above this unique transverse crossing the winding is zero, and
immediately below it the winding is nonzero. this identifies the upper
boundary of the filled body, including when the glyph contains a counter.

let f(d) be the clearance at the right edge of the left mark, and g(d)
the clearance at the left edge of the right mark. these are the minimum
clearances of the respective marks by monotonicity. f decreases strictly
and g increases strictly. their smaller value has its unique maximum at
the crossing if they cross, or at one end of the displacement interval.
the simultaneous threshold set is the intersection of two closed half
intervals with the allowed displacement interval. this also covers endpoint
solutions, singleton threshold sets and negative clearances.

the producer brackets the crossing in the displacement coordinate and
inverts the threshold in each arc's height coordinate. the separate
`verification::verify_paired_clearance` reconstructs the superlevel set
for the threshold and for both claimed maximum bounds. it isolates algebraic
ordinates over rational intervals. ambiguous equality tests can use a
resultant, a polynomial greatest common divisor and sturm root counts to
distinguish the actual branch from other algebraic roots.

the producer accepts lines, quadratics and cubics, up to 512 body segments,
128-bit input numerators and denominators, and refinement depths 1 through
48. coarse refinement or a failed control-hull test can leave the answer
wide or unsupported. the checker accepts proof endpoints up to 4,096 bits
and may reject an unresolved ordering after 384 subdivisions. replay checks
the inequalities in the packet. wider valid enclosures can also pass. the
recorded producer depth is a refinement setting. the bounds describe
unhinted outlines in a common design frame.

general constraints on translating objects have a long history. graphite
also adjusts mark positions using collision margins and movement costs.
the release experiment concerns a signed same-x clearance threshold and
which lattice points satisfy it for one stored glyph.
[configuration space](https://doi.org/10.1109/TC.1983.1676196),
[graphite collision positioning](https://static-scripts.sil.org/cms/sites/projects/download/gdldocumentation/GDLdocumentation.pdf#page=56).

bézier clipping also uses parameter intervals to exclude curve
intersections. opentype anchor tables describe attachment coordinates and
can include device or variation adjustments. the grid in this experiment
specifies allowed design edits to the two outlines. a renderer, anchor
exporter and perceptual spacing model are outside this experiment.
[curve intersection using bézier clipping](https://www.sciencedirect.com/science/article/pii/001044859090039F),
[opentype anchor tables](https://learn.microsoft.com/en-us/typography/opentype/spec/gpos#anchor-tables).

## contour motion

`minimum_contour_motion` asks for a bijection of all contour indices
preserving every directed segment record up to one translation per
contour and cyclic choice of its first segment. the lexicographically
least control point moves by the same translation as the whole contour.
its displacement is the only candidate. after subtracting it, compare the
complete cyclic control records, including degree and orientation. equal
canonical records form a complete bipartite class. each class must have
equal multiplicity on both sides. two empty outlines have one empty
assignment of cost zero.

the objective sums `c(i,j) = dx² + dy²` over matched indices in squared
coordinate units. each contour contributes once. the producer minimizes
in each class and supplies a complete assignment, rational potentials u
and v, and the union of all optimal edges. the checker reconstructs every
eligible edge and tests `u[i] + v[j] <= c(i,j)`, with equality on matched
edges. summing over any bijection bounds its cost below by
`sum(u) + sum(v)`. the submitted bijection attains that bound.

every optimal assignment uses tight edges because its nonnegative slacks
sum to zero. some tight edges occur in no optimum. contract each matched
pair to its row. for a tight edge from i to column j matched to row k,
draw the arc i to k. it belongs to an optimum exactly when k can reach i,
including matched loops. exchanging edges around a directed cycle yields
an optimal bijection. conversely, two bijections differ by alternating
cycles. thus one listed partner for a row is forced, and n listed edges
for n rows imply a unique bijection. the union can contain n² edges, and
incompatible edges in it cannot be chosen together.

for two identical marks moving from (-1,0),(1,0) to (0,-1),(0,1), both
bijections cost 4. a horizontal perturbation of one target by 2^-90
breaks the tie. an exactly split segment can preserve the fill while
breaking this record correspondence. moving an inner square inside a
larger square of the same winding can have positive motion cost with
unchanged fill. component identity and the actual historical edit require
separate evidence.

the unweighted solver defaults to 128 contours per input, 32,768 combined
segments, 256 input bits and 2,000,000 work units. the common anchor
denominator is capped at 8,192 bits. for a class of size k, assignment
requires `O(k³)` arithmetic operations in the worst case. cancellation or exhausted
resources yield no certified minimum. independent tests enumerate all
permutations for small cases, including the 400 pairs of three-mark
multisets on four lattice sites, near ties and coincident contour indices.

## horizontal weight

for dimensionless weight `lambda >= 0` and each eligible whole-glyph
permutation p, let `H` and `V` be the sums of squared horizontal and vertical
displacements. its cost is the line `lambda*H + V`. the certificate lists
each active line of the lower envelope, its closed weight interval and
every permutation having those coefficients. all incident lines count at
a breakpoint, including a line that wins only at that point. the producer
orders lines by slope. replay enumerates permutations independently and
intersects all pairwise cost inequalities. omitting a singleton interval
can change the set of optimal assignments.

this computation admits six contours per side, 64 segments per contour,
256 segments combined, coordinates on a 1/65536 grid and magnitude at
most 2^40. there are at most 720 permutations. in the dejavu sans initial
form of `U+06BD` (gids 6199 and 6211), six permutations preserve all four
directed contours. two lines share `V = 4855000` with horizontal
coefficients `H = 31250` and `H = 93750`.
at zero weight both lines win, with four assignments. at positive weights
below 4, two assignments win. at 4 the line with `H = 0` and `V = 4980000` also wins,
giving three. above 4 only the vertical assignment wins. the breakpoint
equals 125,000/31,250. [proof packets](../evidence/motion-release/weights/initial/).

contour ordering, glyph comparison and parametric assignment have prior
literature and tooling. [fonttools interpolatable](https://fonttools.readthedocs.io/en/latest/varLib/interpolatable.html), [fontforge compareglyphs](https://fontforge.org/docs/scripting/scripting-alpha.html#CompareGlyphs), [diffenator2](https://github.com/googlefonts/diffenator2), [a. volgenant, a note on parametric analysis in linear assignment](https://doi.org/10.1287/opre.1070.0470).

## turkish profile

the versioned profile defines 67 observations on static cmap selections.
a companion manifest binds font hash, gid and contour roles. non-whole
roles partition the glyph. scalar trace extrema use control hulls for one
bound and attained endpoints for the other. widths and heights use
differences of extrema. retraced contours can affect these quantities.
direct area measurements use the regularized nonzero fill.

`K1` measures dot extents, inner spacing and their relation to body width.
`K2` compares mark heights and attempts common-x clearance. `K3` measures
mark bases relative to the i dot base. `K4` measures visible area added
relative to `c`, `C`, `s` or `S` in the shared glyph-origin frame and depth below
y=0 relative to p. the o-overshoot alternative and general connection
are open. `K5` lacks a slope-corrected section solver. `K6` includes dot area
relative to the raw trace bounding rectangle and the dotless/dotted stem
height ratio. a ratio needs a strictly positive denominator lower bound.

json and csv retain wider intervals, zeroes and rows for missing roles,
unsupported envelopes or unresolved topology. direct area rows carry
their own certificate index when verification is enabled. derived ratios
and extents retain their own verification status. atkinson hyperlegible
regular is a separate family used in the profile study. the 287-family
inventory, `TRK` shaping selections and readability assessment lie outside
that replay.
