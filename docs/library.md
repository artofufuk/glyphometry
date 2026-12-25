outline math for font tools

For editor integrations, start with [native plugins](native-plugins.md).
The C11 interface accepts [nodes and handles](anchors.md) and exports
[stored TrueType points](grid.md). The C++ [inverse subdivision](unsubdivide.md)
operation recovers a polynomial segment across related masters.

See [font access](font-access.md) for Unicode coverage, single-character
lookup and the lifetime of a font snapshot.
See [variable fonts](variable.md) for axis normalization, native
instances, advance fitting, interpolation error and knot selection.
[Grid bounds](grid-bounds.md) gives the smallest enclosing grid rectangle
and the exact ticks where a quadratic outline crosses a frame.
[Directional support](support.md) gives tight projections of raw outlines
and the exact parameters of the contributing points.

For two moving boundaries over one design axis, see
[continuous clearance](sweep.md) and [first contact](contact.md).
The C11 functions are `gm_sweep_clearance` and `gm_first_contact`.

See [affine shape search](shapes.md) for `shape_key`, `index_shapes`,
`match_shapes`, independent replay and the C11 shape interface.

the header `glyphometry/glyph_math.hpp` collects the geometry a font editor, a
linter or a build step needs on an `Outline`. coordinates are `cpp_rational`
values in design units, x right and y up. a segment holds 2, 3 or 4 controls
for a line, a quadratic or a cubic. every result is exact unless its
description says that it is enclosed, and an enclosure always contains the
true value. nothing is rounded silently.

for nonzero overlap with bounds on the area, iou and dice, use
[`compare_ink`](ink.md). the same measurement is available as
`gm_compare_ink` in the c11 interface.

```cpp
#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>

using namespace glyphometry;

Font font{std::filesystem::path("MyFont.ttf")};
Outline o = font.outline(152);

auto box = bounds(o);
auto fixed = with_direction(o, Direction::postscript);
auto m = mass_properties(o);
auto tt = to_quadratics(o, Rational(1, 2));
auto at_x_height = crossings(o, 1120);
```

curves

`evaluate(s, t)` returns the point at `t` in [0,1] by de casteljau and
`tangent(s, t)` the first derivative there. `split(s, t)` cuts a segment at
`t` in (0,1) into two segments that meet at `evaluate(s, t)`, and
`subsegment(s, lo, hi)` returns the part between two parameters,
reparametrized to [0,1]. cutting at a rational parameter gives rational
controls, so the cuts an editor makes stay exact.

`elevate(s)` returns the same curve with one more control. a quadratic
`P0 P1 P2` becomes the cubic `P0, (P0 + 2 P1)/3, (2 P1 + P2)/3, P2`, which is
how a truetype outline is stored in cff without changing its shape.
`reversed` traces a segment or a contour backwards. `transformed(o, a)` maps
every control by an `Affine`. bézier curves commute with affine maps, so this
is exact for slant, scale, rotation and mirroring. a mirror reverses every
contour direction.

roots

most questions about a curve come down to the roots of a polynomial in `t`
of degree at most three on [0,1]: where a coordinate has an extreme, where
the curvature changes sign, where the curve meets a line. the library answers
them in one way.

the polynomial is first reduced to its square free part `p / gcd(p, p')`,
computed exactly by euclid's algorithm over the rationals. this part has the
same distinct roots, each simple, so a tangency or an inflection of a
coordinate cannot stall the search. roots at 0 and 1 are tested directly and
divided out. a linear part, or a quadratic part whose discriminant is the
square of a rational, gives its roots in closed form.

otherwise the coefficients are converted to the bernstein basis on the
interval. by descartes' rule of signs in that basis, the number of roots in
the open interval is at most the number of sign changes among the
coefficients and has the same parity. no change means no root and one change
means exactly one. any other count halves the interval, and a midpoint that
is itself a root is recorded and divided out, so no interval ever ends on a
root. each isolating interval is then bisected on the sign of the
polynomial until it is narrower than the tolerance. a result `Roots` holds
the roots found exactly and the open intervals that each enclose one root.

for example the derivative of `y = (t - 1/2)³` has a double root at 1/2. the
square free part is `t - 1/2`, the root is exact, and the sign of the
derivative does not change there, so `extrema` reports no extreme while
`inflections` reports one at 1/2.

contour direction

`orientation(c)` is the sign of the signed area, +1 for counterclockwise.
truetype fills clockwise outer contours and postscript fills counterclockwise
ones. `with_direction(o, d)` first proves with `fill_moments` that the contours
are simple and disjoint, then reverses contours so that even nesting depth is
filled and odd depth is a hole. the result draws the even-odd fill of the
input under the nonzero rule. crossing, touching or self-intersecting contours
return nothing instead of a guess. the reader fixture
`experiments/reader/fixtures/cubic-cases.otf` gid 1 is an example: its cubic
crosses the closing line, which the certificate reports.

bounds

`bounds(o, tolerance)` returns a box containing the outline. the endpoints of
a segment are always attained. if all controls of an axis lie between them,
the endpoints are the extremes. otherwise the extremes are at roots of the
derivative. a quadratic has one, `t = (p0 - p1) / (p0 - 2 p1 + p2)`, always
rational. a cubic has a quadratic derivative `a t² + b t + c` whose roots are
exact when `b² - 4ac` is a rational square. an irrational root is bracketed by
bisection and the value is enclosed by the control hull of the subcurve over
the bracket, which shrinks until it is narrower than the tolerance. `exact`
is true when every side is attained. otherwise each side lies at most the
tolerance beyond the true extreme, never inside it.

nodes, extremes and inflections

`joins(c)` classifies node `i`, between segment `i` and the next, from the
incoming and outgoing tangents `u` and `v`. the node is a corner unless
`u × v = 0`. with `u · v < 0` it is a cusp. otherwise it is smooth, and it is
curvature continuous when both sides also have the same signed curvature. a
zero end derivative, as when a handle is retracted onto its node, falls back
to the nearest distinct control, and such a node is at most smooth. the tests
are exact, so a node is never called smooth because two directions are merely
close.

`curvature(s, t)` returns the parts of `κ = (x' y'' - y' x'') / (x'² + y'²)^(3/2)`
as two exact rationals, the cross product and the squared speed. two signed
curvatures `c₁ / s₁^(3/2)` and `c₂ / s₂^(3/2)` are equal exactly when the signs
of `c₁` and `c₂` agree and `c₁² s₂³ = c₂² s₁³`, which is how curvature
continuity is decided without a square root. `value()` converts to floating
point for drawing a curvature comb. for `y = x²` written as the quadratic
`(0,0) (1/2,0) (1,1)` the curvature at the origin is 2. two quadratics that
meet at an implied truetype point can be curvature continuous, while a line
running into a tangent arc is smooth but not.

`extrema(s)` returns the parameters in (0,1) where x or y has a local
extreme, the sign changes of the derivative. `inflections(s)` returns the sign
changes of `x' y'' - y' x''`, a polynomial of degree at most two for a cubic
and a constant for a quadratic, which therefore never inflects.
`with_extrema(c)` splits each segment at its exact extremes, the usual font
quality rule that every horizontal and vertical extreme carries a node.
slanting a glyph moves its extremes off the nodes, and after `with_extrema`
every segment of a quadratic outline is monotone in both axes again.

horizontal crossings

`crossings(o, y)` lists where the outline meets the horizontal line at height
`y`, sorted by x. this is the measurement behind sidebearings at the x height,
stem widths, overshoot checks and the distance between two glyphs at a given
height. along each segment the roots of `y(t) - y` are found as above. a root
is exact when rational, and otherwise its x is enclosed by the control hull
of the subcurve over the root's interval.

each crossing has a direction, +1 where the outline rises through the line,
-1 where it falls and 0 where it touches and turns back. at an interior root
the direction follows from the first derivative of `y(t) - y` that does not
vanish there: an odd order crosses and an even order touches. at a node it
follows from the side of the line on which the neighbouring segments leave
and arrive. a part of the outline lying on the line, such as the flat top of
a stem, is skipped, and its two ends count as one crossing or touch. the
directions of a closed outline sum to zero, and the nonzero fill along the
line is where their running sum from the left is nonzero. the lower edges of
the dots of `Ö` in dejavu sans 2.35 lie on y = 1667, and the line there
reports two touches.

nearest point

`nearest(o, q, tolerance)` returns a point on the outline whose distance to
`q` is within the tolerance of the smallest distance, with the segment and
parameter where it is attained, and an interval for the squared smallest
distance. a line is settled at once by projecting `q` onto it, a rational
parameter clamped to [0,1]. curves go through a branch and bound over
subdivided pieces. the squared distance from `q` to the convex hull of a
piece's controls is a lower bound for the piece, computed exactly as zero
inside a triangle of controls and otherwise as the smallest distance to a
chord between two controls. the hull of a short piece hugs the curve to
second order, so the bound tightens quickly where a bounding box would not.
every evaluated point is an upper bound for the whole outline. the piece with
the smallest lower bound is split next, and pieces that cannot beat the best
point are dropped. the search stops when the upper bound `U` and the
smallest lower bound `L` satisfy `U - L ≤ tolerance²`, because
`√U - √L ≤ √(U - L)`. a work budget can stop it earlier with a wider
interval that is still valid. on the 761 glyphs of the atkinson hyperlegible
and dejavu sans fixtures every query met the tolerance.
this is the hit test of an editor with a guarantee.

outline and horizontal distances

`curve_distance(a, b, tolerance)` returns the minimum euclidean distance between
two outlines as curves, using branch and bound over segment pairs bounded by
the exact squared distance between the convex hulls of their controls (skipping
collinear control triples) and settling line pairs in closed form.
`fill_distance(a, b, tolerance)` extends this to nonzero fills: when the curve
distance reaches zero, or when a contour of one lies inside or on the boundary
of the other, `overlapping` is set and all bounds are zero.
`horizontal_distance(left, right, tolerance)` bounds the infimum of
`x_right(y) - x_left(y)` over shared heights. A negative gap means the
horizontal order reverses somewhere. Ink overlap and optical kerning
require additional information. The search splits at rational height
extrema and at rational horizontal extrema of flat arcs. It bounds
each pair using a slice through the Minkowski difference of its control
hulls. On a work stop the interval may be wider than requested. An
empty result means no common height was certified.

hausdorff distance

`directed_hausdorff(a, b, tolerance)` encloses `sup_{p in a} inf_{q in b} |p - q|`,
and `hausdorff_distance(a, b, tolerance)` takes the maximum over both
directions. `FastOutline` suggests candidate points on `b` which are evaluated
exactly on `b` as untrusted witnesses: the maximum distance from a subcurve's
controls to any point on `b`, or the chord-tube bound from a matching subsegment
of `b`, gives a proved upper bound on the piece while `nearest` certifies the
lower bound at the worst sample point. matching segments are skipped at once.

parallel offsets

`offset_curve(segment, distance, tolerance)` shifts a segment to the left by
signed `distance` along its unit normal, pre-splitting cubics and quadratics at
cusps, inflections and extremes and quantizing endpoints on a dyadic grid so
joined pieces meet identically. each candidate quadratic or cubic piece `Q` is
proved over all `t` in `[0,1]` by checking positivity of the exact polynomials
`s = Tx^2 + Ty^2`, `A = 2 d (D · N)` and `A^2 - (|D|^2 + d^2 - eps'^2)^2 s`
on `[0,1]` via bernstein subdivision (using the reduced hodograph for retracted
handles), bisecting until every piece passes. `offset_outline(outline, distance,
join, direction, tolerance, miter_limit)` normalizes simple disjoint outlines
and applies `round` (certified circular arcs), `miter` (with bevel fallback past
`miter_limit`) or `bevel` joins. outward offsets resolve overlaps directly,
while inward offsets subtract per-contour boundary bands so thin stems narrower
than `2 |distance|` vanish cleanly instead of inverting their winding.

point inside

`contains(o, p)` answers the nonzero fill test exactly and returns nothing
for a point on the outline, where a hit test should prefer the outline
itself. the exact predicate first checks for a common zero of the two
coordinate polynomials relative to the query. it then counts crossings
using the cauchy index of x/y. the index gives the signed crossing count
on the right minus the count on the left. the endpoint height change gives
their sum. one-sided signs account for roots at shared nodes.

line sections

```cpp
#include <glyphometry/section.hpp>

auto cut = glyphometry::compare_section(before, after, {400, 0}, {0, 1});
if (cut.section) {
    auto added = cut.section->length(glyphometry::RegionOp::added);
    auto removed = cut.section->length(glyphometry::RegionOp::removed);
}
```

the probe covers the whole line `origin + s * direction`. all bounds use
the parameter s. multiply by the norm of the direction for physical length.
both outlines must share their units per em and frame.

project each segment onto the probe and its normal. a strict sign on all
interior bernstein weights excludes an interior crossing when the normal
controls have one sign. linear crossings are solved directly. subdivision
encloses every remaining possible contact in a closed band. merging the
bands leaves open intervals where both winding numbers are constant, so
one exact classification per interval suffices. the lower bound of a
region is the sum of its classified lengths. adding the total band width
gives an upper bound. the default maximum width is 1/1024.

`Section::runs` records these open intervals and both windings. the seven
lengths follow `RegionOp`. coincident nonconstant segments, cancellation,
incompatible frames, invalid inputs and budget stops have distinct statuses
and return no section. subdivision stops after 64 levels. the section
result is local to the library and has no serialized replay format.

arc length

the length of a bézier curve is not a rational number in general.
`arc_length(s, tolerance)` returns rationals `lower ≤ L ≤ upper`. the chord
never exceeds the arc and the control polygon never falls short of it,
because the curve lies in the convex hull of every subdivision. the curve is
halved until the gap is within a share of the tolerance that halves with each
level, so the shares sum to the tolerance. square roots are enclosed by
integer square roots scaled by 2⁶⁴. the perimeter of `Ö` in dejavu sans 2.35
lies in an interval narrower than 1/1000 unit around 9803.948.
the split limit is 65,536 per length query and the depth limit is 24.
inspect the enclosure width when the tolerance matters.

`parameter_at_arc_length` only discards parameters after proving the
prefix length is above or below the target. a second probe avoids a tie at
the first. an unresolved inverse returns no value.

truetype output

`to_quadratics(c, tolerance)` replaces each cubic by quadratics. on a piece
`P0..P3` the quadratic with control `Q = (3 P1 + 3 P2 - P0 - P3) / 4`, written
as a cubic, differs from the piece by `D/2 · t(1-t)(1-2t)` with
`D = P3 - 3 P2 + 3 P1 - P0`. the factor peaks at `√3/18`, so corresponding
points are at most `√3/36 |D|` apart, which also bounds the hausdorff
distance. equal parameter pieces of a cubic scale `D` by `1/n³`, so the
function takes the smallest `n` with `|D|²/432 ≤ n⁶ tolerance²`, an exact
rational test. the pieces meet at points of the cubic, but their tangents
there generally differ from the cubic's, so a join between pieces is a corner
within the tolerance rather than an exact smooth node.

`truetype_points(c)` writes the on-curve and off-curve points of a quadratic
contour, leaving an on-curve point implied when it is the midpoint of the two
neighbouring controls. `from_truetype_points` reads such a list back with the
rule of the font reader. the first stored point may be off curve. when
both ends are controls their midpoint starts the contour. a contour of
controls alone is valid. the tests check that the round trip reproduces
every contour of `Ö` in dejavu sans 2.35 exactly.

for corresponding masters use [quadratic_plan](quadratic-plan.md) to
select common segment boundaries. [truetype_plan](truetype-plan.md)
then chooses a shared set of stored points and verifies the rounded
curves against the original outlines.

smooth truetype output

`to_smooth_quadratics(c, tolerance)` keeps the tangent directions of the
cubics, so a smooth node stays smooth in the converted font. each cubic is
first cut at its inflections, since a quadratic cannot turn both ways. a piece
`P0..P3` then becomes the quadratic whose control `Q` is the meeting point of
the two end tangents, accepted only when `Q` lies ahead of both ends. written
as a cubic the quadratic has controls `P0, (P0 + 2Q)/3, (2Q + P3)/3, P3`, so
the difference to the piece has controls `0, D1, D2, 0` and corresponding
points are at most `max(|D1|, |D2|)` apart. a piece is halved until that
bound is within tolerance. beside an inflection the bound only shrinks
linearly with the piece, which is why halving is used rather than an even
split: the pieces get short near the inflection and stay long elsewhere.
an inflection at an irrational parameter is cut at the middle of its
enclosure, and only the two pieces beside that cut may fall back to the
control of `to_quadratics`.

intersections

`intersections(a, b)` finds every common point of two segments. a line has
the implicit equation `n · (p - p0) = 0`. a quadratic or a cubic is
implicitized by the bezout matrix of its two coordinate polynomials, whose
determinant is a polynomial in `x, y` that vanishes exactly on the curve.
substituting the other segment gives a polynomial in its parameter, of degree
at most 9 for two cubics, whose roots in [0,1] are isolated as above. this is
done in both directions and the candidates on `a` are paired with those on
`b` whose enclosing hulls overlap. pairs that remain ambiguous are refined
with a sixteenth of the tolerance, at most 24 times. a rational root on both
sides gives an exact point. when the substituted polynomial vanishes
identically the curves share a piece, `coincident` is set and the ends of the
shared piece are reported.

overlaps and boolean operations

`remove_overlaps(o)` returns the nonzero fill of `o` as contours that neither
cross nor overlap, and `combine(a, b, op)` unites, intersects, subtracts or
takes the exclusive or of two fills. every segment is split at its
intersections with all others. an irrational intersection is replaced by a
rational point inside its enclosure, and points closer than the tolerance are
merged into one vertex. each piece is then judged by the exact winding
numbers just left and right of the middle of the original curve, which is
the step that decides which pieces belong to the result. kept pieces are
linked at each vertex by the sharpest left turn, pieces that run along each
other are kept once, and pieces of the same segment or collinear lines are
joined again. the result has the requested direction. exact input with
rational crossings gives the exact fill, otherwise the boundary moves by
about the tolerance near the replaced points. the tests check union,
intersection, difference and exclusive or of squares, a ring, a figure eight
split at its crossing, a shared edge and two curved lenses whose union area
must fall inside the certified interval of the exact region, and the
inclusion exclusion identity on every contour pair of `Ą` in dejavu sans.

fast double path

`glyphometry/fast_math.hpp` is for work that runs while the pointer moves.
`FastOutline` converts an outline once to doubles and keeps the exact outline
beside it. `contains(x, y)` bounds each segment with control boxes, splitting
a box at most 16 times before a rational fallback. a box wholly to the
right contributes the net endpoint height change. the filter accounts for
rounding of the control points and averages. `exact_fallbacks()` counts
fallbacks across concurrent queries on the same object.

`nearest`, `crossings` and `bounds` use floating-point roots. signed distance
uses the exact membership sign and a floating-point magnitude. the fast
copy accepts closed contours with coordinate magnitudes up to 1e150.

variable glyphs

`compatibility(a, b)` checks that the masters have the same positive
units per em, the same nonempty coordinate frame, equal contour and
segment counts and matching segment degrees. It names the first
mismatch. `direction_flips` records different contour orientations.
A change of area sign forces a zero, which can also occur by cancellation.
`interpolate(a, b, t)` mixes corresponding controls exactly.
`unsafe_instances(a, b, steps)` samples the fill certificate at
`t = k/steps` and returns instances where simplicity and separation
could not be proved. It does not check tangent continuity.

`match_masters(a, b)` brings master `b` into point correspondence with `a`.
it repairs contours stored in another order, starting at another node or
running the other way. every contour of `b` is fitted to every contour of
`a`: all rotations are tried, reversed when the orientation differs, those
with matching segment degrees are scored by the exact squared distance of
corresponding controls after centring, and contours are then paired by an
exact minimum cost assignment (hungarian method) that also weighs how far
the contour centres lie from the outline centre. translating a master leaves
the result unchanged; scaling or slanting it may not. ties keep the stored
order and start. Structural compatibility alone does not imply that
the original pairing minimizes the cost. `order`,
`rotated` and `reversed` report what was changed.

For four corresponding corners, [two-axis area models](area.md) compute
the signed area of each contour and their sum over a bilinear cell.
Use `classify` for an exact threshold decision, `locate` for one axis
box attaining a level and `extrema` for global area bounds.

[`audit_joins`](joins.md) tests regular tangent continuity or a chosen
angular limit over the same cell. It returns a failing location and,
for acute turns, bounds on the maximum tangent. The C11 entry point
is `gm_audit_joins`.

`interpolation_hazards(a, b)` checks the open path between compatible
masters. Signed area, control differences and tangent products have
degree at most two in the axis parameter. The cubic double-point
predicates have degree at most four. Roots are exact or enclosed
within tolerance.

- `area_zero` reports vanishing signed area.
- `control_collapse` records distinct reversal times of consecutive
  controls on a segment.
- `smoothness_lost` identifies regular joins that lose a common
  direction throughout the open axis.
- `cusp` gives the two endpoints of an open interval of antiparallel
  tangents. A right angle alone does not count.
- `cubic_cusp` and `cubic_loop` include isolated events, interruptions
  and transitions, including a double point at a segment endpoint.
  The classifier compares the event itself and both adjacent intervals
  using polynomial signs. An empty time list indicates persistence.

This check covers individual cubic segments. Intersections between
different segments and collinear retracing require separate tests.

`self_intersection(segment)` finds the double point of a cubic in closed
form. with `B(s) = a s^3 + b s^2 + c s + d`, a point where `B(s) = B(u)` and
`s != u` satisfies `a (S^2 - P) + b S + c = 0` for `S = s + u` and
`P = s u`. crossing with `a` leaves a linear equation for `S`, then `P`
follows and `s`, `u` are the roots of `z^2 - S z + P`. only that last square
root can be irrational; it is then enclosed by bisection until both
parameters are decided against the ends of the segment. a zero discriminant
is a cusp. a cubic whose controls lie on one line is reported as `collinear`.

fill certificate

`fill_moments` proves that the contours are simple and pairwise disjoint
before it trusts the area. besides crossings it has to accept the shapes
editors produce: a handle retracted onto its node, two segments that continue
in a straight line, and a cusp. a zero hodograph difference is ignored when
checking that a piece is monotone. at a joint, the two outgoing directions
are compared by a cone test that also accepts opposite rays on one line. at
a cusp the two pieces leave in the same direction, so the test instead
checks with a polynomial that each lies strictly on its own side of the
common tangent. when none of these decides, the exact intersections of the
two pieces are computed and they must meet only at the joint. on all glyphs
of atkinson hyperlegible, bangers and dejavu sans 2.35 the certificate
succeeds except for one dejavu glyph, `ţ`, whose comma truly touches the
stem at a point.

mass properties

`mass_properties(o)` returns the area, centroid and central second moments
`xx = ∫(x - cx)²`, `xy = ∫(x - cx)(y - cy)` and `yy = ∫(y - cy)²` of the
nonzero fill as exact rationals. it uses the certified face decomposition
described under exact fill measures in [geometry](geometry.md), so overlapping
same-direction contours count once. `principal_angle` returns, in floating
point, the direction `½ atan2(2xy, xx - yy)` of greatest spread. the centroid
can serve as an optical center for spacing and the principal angle as an
estimate of the stress or slant of a stroke. for a rectangle of width `w` and
height `h` the moments are `w³h/12` and `wh³/12`.

example program

`glyphometry-glyph-info font gid` prints, for one glyph, the contour
directions, the curvature continuous, smooth and cusp nodes, the extremes off
nodes, the inflections and the quadratic count for truetype output (together with
its certified hausdorff distance), then the bounds, the horizontal extent at
half height, the perimeter, the fill certificate, the area, the centroid and
the principal axis. passing a second font and gid (`glyphometry-glyph-info
font1 gid1 font2 gid2`) compares the two glyphs and prints their curve, fill,
horizontal and hausdorff distances.

```sh
install/bin/glyphometry-glyph-info fixtures/historical/DejaVuSans-2.35.ttf 152
```

for `Ö` it reports truetype directions, the exact box 115 .. 1497 by
-29 .. 1870 and the area 10417531/12.

layout tables

`LayoutTable(bytes, kind)` in `<glyphometry/layout.hpp>` reads a GSUB or GPOS
table, for example `face.table("GPOS")`, without shaping text. it lists the
language systems with their features, the features with their lookups and
the lookups with their type, flag and subtables; extension lookups (GSUB 7,
GPOS 9) report the type of the subtables behind them. queries follow the
order in which a shaper tries subtables, so the first subtable that matches
wins and a PairPos format 1 subtable without the pair passes it on:

- `single_substitute(lookup, glyph)` and `single_substitutions(lookup)` for
  lookup type 1;
- `ligature(lookup, glyphs)` and `ligatures(lookup)` for lookup type 4;
- `pair_value(lookup, first, second)` for lookup type 2, with the placement
  and advance changes of the first glyph.

every count, offset and record is checked against the table, coverage
lists must be in glyph order, and reading or listing stops at a fixed
amount of work, so a damaged or hostile table throws instead of reading
outside the table or running for hours. other lookup types are listed but
not queried.

`glyphometry-layout-info font [GSUB | GPOS first second ... | GPOS -]` prints
the same data one item per line (`language`, `feature`, `lookup`, `single`,
`ligature`, `pair`), for tests and tools that compare a font's layout with
what they expect.

```sh
install/bin/glyphometry-layout-info fixtures/raleway/source/Raleway.ttf GPOS 1 205
```

prints Raleway's language systems, features and lookups, then
`pair 0 1 205 0 0 -61 0`: the kerning of `A` before `V`.

`Shaper` (`glyphometry/shaper.hpp`) applies the lookups of selected features
to a run of text and returns glyphs, clusters, advances and offsets, as a
text engine would draw them. see [shaping](shaping.md) for the lookup types,
flags and limits, and `glyphometry-shape font text` for the command line.

`ColorFont` (`glyphometry/color.hpp`) reads palettes, layers, gradients,
pictures and SVG documents of glyphs. see [color](color.md) and
`glyphometry-color`.

`subset_font` (`glyphometry/subset.hpp`) writes a font with some of its
glyphs. see [subsets](subset.md) and `glyphometry-subset`.

c api and font engine bindings

`glyphometry/c_api.h` exposes a C11 ABI with opaque handles (`gm_font_t`,
`gm_outline_t`, `gm_fast_outline_t`) and thread-local error strings
(`gm_last_error`), without letting C++ exceptions cross the boundary. it
supports opening fonts from a file or memory buffer, looking up unicode code
points (`gm_font_lookup`), building custom outlines (`gm_outline_move_to`,
`line_to`, `quad_to`, `cubic_to`, `close`), emitting outlines to a renderer via
`gm_outline_visit` (`gm_path_sink_t`), running booleans, offsets, distances and
quadratic conversion, and rendering exact-sign signed distance fields with
`gm_fast_render_sdf_into`. pass the number of available floats as the final
argument. an undersized buffer is left untouched. the original
`gm_fast_render_sdf` assumes the caller provided width times height floats.
both calls limit a field to 16,777,216 pixels. bounds, perimeter and
distance intervals are rounded outward when returned as doubles.

passing `-DGLYPHOMETRY_BUILD_SHARED_C_API=ON` to cmake installs the shared
library. a c11 project can link it with the following two commands.

```cmake
find_package(glyphometry 0.37 CONFIG REQUIRED COMPONENTS c_api)
target_link_libraries(my_program PRIVATE glyphometry::c_api)
```
