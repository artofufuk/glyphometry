#pragma once

// Exact outline operations for font tools. Every function works in rationals
// on lines, quadratics and cubics in the glyph frame, x right and y up.

#include <glyphometry/components.hpp>
#include <glyphometry/measure.hpp>

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace glyphometry {

// Point and first derivative of a segment at parameter t in [0,1].
Point evaluate(const Segment &segment, const Rational &t);
Point tangent(const Segment &segment, const Rational &t);

// De Casteljau split at t in (0,1). The halves meet at evaluate(segment, t).
std::pair<Segment, Segment> split(const Segment &segment, const Rational &t);

// The part of a segment between parameters lo < hi, reparametrized to [0,1].
Segment subsegment(const Segment &segment, const Rational &lo, const Rational &hi);

// The same curve with one more control: a line becomes a quadratic and a
// quadratic becomes the cubic a postscript outline would store.
Segment elevate(const Segment &segment);

Segment reversed(const Segment &segment);
Contour reversed(const Contour &contour);
Outline reversed(const Outline &outline);

// Applies the affine map to every control. Bezier curves commute with affine
// maps, so the result is exactly the mapped curve, contour or outline.
Segment transformed(const Segment &segment, const Affine &map);
Contour transformed(const Contour &contour, const Affine &map);
Outline transformed(const Outline &outline, const Affine &map);

// Lossless exact cleanup: drops zero-length segments, reduces monotone
// collinear curves to lines, merges consecutive same-direction collinear lines
// (including cyclically), and drops empty contours in an outline.
Contour simplified(const Contour &contour);
Outline simplified(const Outline &outline);

// +1 for counterclockwise, -1 for clockwise, 0 for zero signed area.
int orientation(const Contour &contour);

// Filled faces run clockwise in truetype and counterclockwise in postscript.
enum class Direction { truetype, postscript };

// Reorients contours by nesting depth: even depth is filled, odd depth is a
// hole, as an even-odd fill would draw it. Empty contours are dropped. Returns
// nothing unless fill_moments proves the contours simple and disjoint.
std::optional<Outline> with_direction(const Outline &outline, Direction direction);

struct Bounds {
    Rational xmin{}, ymin{}, xmax{}, ymax{};
    bool exact = true; // every side is attained by the outline
};

// A box that contains the outline. When every line, quadratic and cubic has
// rational extrema the box is exact. Otherwise each side lies at most
// tolerance outside the attained extreme. An empty outline gives nothing.
std::optional<Bounds> bounds(const Outline &outline, const Rational &tolerance = Rational(1, 1024));

struct MassProperties {
    Rational area{};
    Point centroid;
    Rational xx{}, xy{}, yy{}; // second moments about the centroid
};

// Area, centroid and central second moments of the nonzero fill. Returns
// nothing when fill_moments stops or the fill is empty.
std::optional<MassProperties> mass_properties(const Outline &outline);

// Angle in radians of the principal axis with the larger second moment of
// distance, measured from the x axis in (-pi/2, pi/2]. Floating point.
double principal_angle(const MassProperties &properties);

// Nonzero fill test. Returns nothing for a point on the outline.
std::optional<bool> contains(const Outline &outline, const Point &point);

// Parameters of a segment, found exactly where they are rational and otherwise
// enclosed in open intervals of width at most the tolerance. Each interval
// holds exactly one root of the polynomial it was isolated for.
struct Roots {
    std::vector<Rational> exact;
    std::vector<std::array<Rational, 2>> enclosed;
};

// Curvature at t is cross / speed2^(3/2), with cross = x' y'' - y' x'' and
// speed2 = x'^2 + y'^2. Positive cross turns left. Both parts are exact.
struct Curvature {
    Rational cross{}, speed2{};
    double value() const; // floating point; NaN where the speed is zero
};
Curvature curvature(const Segment &segment, const Rational &t);

// How segment i meets segment i + 1, cyclically. curvature_continuous is a
// smooth node where both sides have the same signed curvature (G2). smooth
// has parallel tangents in the same direction (G1). A zero end derivative uses
// the nearest distinct control, and such a node is at most smooth.
enum class Join { curvature_continuous, smooth, corner, cusp };
const char *name(Join kind);
std::vector<Join> joins(const Contour &contour);

// Parameters in (0,1) where x or y has a local extreme, sorted.
Roots extrema(const Segment &segment, const Rational &tolerance = Rational(1, 1 << 20));

// Parameters in (0,1) where the curvature changes sign. Lines and
// quadratics have none.
Roots inflections(const Segment &segment, const Rational &tolerance = Rational(1, 1 << 20));

// Splits every segment at its exact interior extremes, so that each such
// extreme lies on a node. unresolved counts extremes at irrational parameters.
struct ExtremaSplit {
    Contour contour;
    std::size_t added = 0, unresolved = 0;
};
ExtremaSplit with_extrema(const Contour &contour);

struct OutlineExtremaSplit {
    Outline outline;
    std::size_t added = 0, unresolved = 0;
};
OutlineExtremaSplit with_extrema(const Outline &outline);

// Where the outline meets the horizontal line at height y, sorted by x. The
// parameter and x are exact when the root is rational, otherwise enclosed
// within tolerance in t; x is enclosed by the control hull of that piece.
// direction is +1 where the outline rises through the line, -1 where it
// falls and 0 where it touches and turns back. A node on the line is reported
// once, on the segment it starts, and parts lying on the line are skipped,
// their ends counting as one crossing or touch. For a closed outline the
// directions sum to zero, and the nonzero fill along the line is where the
// running sum of directions from the left is nonzero.
struct Crossing {
    std::size_t contour = 0, segment = 0;
    Rational t_lower{}, t_upper{}, x_lower{}, x_upper{};
    int direction = 0;
};
std::vector<Crossing> crossings(const Outline &outline, const Rational &y,
                                const Rational &tolerance = Rational(1, 1 << 20));

// A point of the outline whose distance to the query is within tolerance of
// the smallest distance. distance2 encloses the squared smallest distance and
// point is attained at parameter t of the given segment. Lines are projected
// exactly. A work budget can leave a wider interval, which stays valid.
struct Nearest {
    std::size_t contour = 0, segment = 0;
    Rational t{};
    Point point;
    Rational distance2_lower{}, distance2_upper{};
};
std::optional<Nearest> nearest(const Outline &outline, const Point &query,
                               const Rational &tolerance = Rational(1, 1024));

// Minimum Euclidean distance between two outlines as curves, or between
// their nonzero fills. point_a and point_b are attained at ta and tb on
// the named segments, distance2 encloses the squared minimum distance and
// lower..upper encloses the distance within tolerance (or wider if the
// step budget is reached). For fill_distance, overlapping is true and all
// bounds are zero when the fills share an interior or boundary point.
// Nothing when either outline has no segments.
struct OutlineDistance {
    std::size_t contour_a = 0, segment_a = 0;
    Rational ta{};
    Point point_a;
    std::size_t contour_b = 0, segment_b = 0;
    Rational tb{};
    Point point_b;
    Rational distance2_lower{}, distance2_upper{};
    Rational lower{}, upper{};
    bool overlapping = false;
};
std::optional<OutlineDistance> curve_distance(const Outline &a, const Outline &b,
                                              const Rational &tolerance = Rational(1, 1024));
std::optional<OutlineDistance> fill_distance(const Outline &a, const Outline &b,
                                             const Rational &tolerance = Rational(1, 1024));

// Minimum signed horizontal separation inf_y (x_right(y) - x_left(y)) over
// all heights y attained by both outlines, the exact quantity behind
// optical kerning and collision-free spacing. Negative values mean right
// reaches left of left at some shared height. Nothing when either outline
// has no segments or no shared height is certified.
struct HorizontalDistance {
    Rational lower{}, upper{};
    Rational y{};
};
std::optional<HorizontalDistance> horizontal_distance(const Outline &left, const Outline &right,
                                                      const Rational &tolerance = Rational(1, 1024));

// Directed Hausdorff distance sup_{p in a} inf_{q in b} |p - q|, and the
// symmetric Hausdorff distance max(directed(a, b), directed(b, a)).
// point (on the further outline; from_b is true in hausdorff_distance
// when b was further from a) is attained at t and realizes distance2_lower
// against the other outline. lower..upper encloses the distance within
// tolerance unless the step budget is reached. Nothing on an empty outline.
struct HausdorffResult {
    std::size_t contour = 0, segment = 0;
    Rational t{};
    Point point;
    bool from_b = false;
    Rational distance2_lower{}, distance2_upper{};
    Rational lower{}, upper{};
};
std::optional<HausdorffResult> directed_hausdorff(const Outline &a, const Outline &b,
                                                  const Rational &tolerance = Rational(1, 1024));
std::optional<HausdorffResult> hausdorff_distance(const Outline &a, const Outline &b,
                                                  const Rational &tolerance = Rational(1, 1024));

// Parallel offset of a segment by signed distance d to the left of its
// travel direction: B(t) + d N(t) / |B'(t)| with N(t) = (-y'(t), x'(t)).
// Each returned segment Q is algebraically certified over all t in [0,1]
// to stay within tolerance of the true offset of its subsegment of B.
// Interior cusps of a cubic are split first; retracted handles use the
// reduced hodograph. Returns nothing when max_depth is exceeded.
std::optional<std::vector<Segment>> offset_curve(const Segment &segment, const Rational &distance,
                                                 const Rational &tolerance = Rational(1, 64),
                                                 unsigned max_depth = 14);

enum class OffsetJoin { round, miter, bevel };

// Offsets the nonzero fill of a simple, disjoint outline outward by
// distance > 0 or inward by distance < 0, joining convex corners by a
// certified arc, a miter (bevelled beyond miter_limit * |distance|) or a
// bevel, and removing self-intersections and contour overlaps.
std::optional<Outline> offset_outline(const Outline &outline, const Rational &distance,
                                      OffsetJoin join = OffsetJoin::round,
                                      Direction direction = Direction::truetype,
                                      const Rational &tolerance = Rational(1, 64),
                                      const Rational &miter_limit = 4);

// A common point of two segments. The parameters on a and b and the point are
// exact when exact is true, and otherwise enclosed: the parameters within
// tolerance and the point by the control hulls of both pieces.
struct Intersection {
    Rational ta_lower{}, ta_upper{}, tb_lower{}, tb_upper{};
    Point lower, upper; // corners of a box holding the point
    bool exact = false;
};

// All common points of two segments, sorted by the parameter on a. When the
// segments share a piece of curve, coincident is true and points lists only
// common endpoints of that piece. The method substitutes each segment into the
// implicit equation of the other, isolates the roots of the two resulting
// polynomials and pairs them; see docs/library.md.
struct IntersectionSet {
    std::vector<Intersection> points;
    bool coincident = false;
};
IntersectionSet intersections(const Segment &a, const Segment &b,
                              const Rational &tolerance = Rational(1, 1 << 20));

// Boolean operations on fills. The inputs are read with the nonzero rule.
// Segments are split at their intersections, each piece is kept when the fill
// differs on its two sides, and the kept pieces are linked into contours with
// the fill on the requested side. Intersections at irrational points are
// replaced by a rational point inside their enclosure, and points closer than
// tolerance are merged, so the result may differ from the exact boundary by
// about tolerance near such points. Returns nothing when a step cannot be
// completed, for example when a sample point beside a piece cannot be placed
// off the outline.
enum class BooleanOp { unite, intersect, subtract, exclusive };
std::optional<Outline> remove_overlaps(const Outline &outline, Direction direction = Direction::truetype,
                                       const Rational &tolerance = Rational(1, 1024));
std::optional<Outline> combine(const Outline &a, const Outline &b, BooleanOp op,
                               Direction direction = Direction::truetype,
                               const Rational &tolerance = Rational(1, 1024));

// Arc length enclosed between the chord and the control polygon length of
// adaptive subdivisions, with square roots bounded by rationals. The width is
// targeted at tolerance. Depth 24, 65,536 splits per query and square
// root rounding may leave a wider enclosure. Both bounds stay valid.
struct LengthInterval {
    Rational lower{}, upper{};
};
LengthInterval arc_length(const Segment &segment, const Rational &tolerance = Rational(1, 1024));
LengthInterval arc_length(const Outline &outline, const Rational &tolerance = Rational(1, 1024));

// Quadratic approximation for truetype output. A cubic is cut into n equal
// parameter pieces and each piece P0..P3 becomes the quadratic with control
// (3 P1 + 3 P2 - P0 - P3) / 4. The distance between corresponding points is
// at most sqrt(3)/36 |P3 - 3 P2 + 3 P1 - P0|, and n is the smallest count for
// which this is at most tolerance. Lines and quadratics are kept. Returns
// nothing when a cubic needs more than max_pieces.
std::optional<Contour> to_quadratics(const Contour &contour, const Rational &tolerance,
                                     unsigned max_pieces = 64);
std::optional<Outline> to_quadratics(const Outline &outline, const Rational &tolerance,
                                     unsigned max_pieces = 64);

// Quadratic approximation that keeps tangent directions, so that smooth
// cubic nodes stay smooth. Cubics are first cut at their inflections. Each
// piece P0..P3 becomes the quadratic whose control is the meeting point of
// the end tangents, used only when that point lies ahead of both ends. The
// difference to the piece, written as a cubic, has controls 0, D1, D2, 0, so
// corresponding points are at most max(|D1|, |D2|) apart; a piece is halved
// until this bound is within tolerance. Only a piece next to an inflection at an irrational parameter
// may fall back to the control of to_quadratics, since the cut there is not
// exactly at the inflection. Returns nothing when an arc between inflections needs more than max_pieces.
std::optional<Contour> to_smooth_quadratics(const Contour &contour, const Rational &tolerance,
                                            unsigned max_pieces = 64);
std::optional<Outline> to_smooth_quadratics(const Outline &outline, const Rational &tolerance,
                                            unsigned max_pieces = 64);

// Masters of a variable glyph must match in structure to interpolate.
// compatible is false with a description of the first mismatch in contour or
// segment count or segment degree. direction_flips lists contours whose
// orientation differs between the masters, a common source of interpolation
// errors even when the structure matches.
struct Compatibility {
    bool compatible = true;
    std::string problem;
    std::vector<std::size_t> direction_flips;
};
Compatibility compatibility(const Outline &a, const Outline &b);

// Brings master b into point correspondence with master a, repairing the
// usual reasons masters fail to interpolate cleanly: contours stored in a
// different order, starting at a different node or running the other way.
//
// Each contour of b is first fitted to each contour of a. A fit tries every
// cyclic rotation of the b contour, reversed when its orientation differs
// from the a contour, keeps those whose segment degrees match, and scores
// them by the exact sum of squared distances between corresponding controls
// after both contours are centred on the mean of their nodes. Contours are
// then paired by an exact minimum cost assignment whose cost adds, to each
// fit, the squared distance between the contour centres measured from the
// centre of each whole outline, weighted by the control count. Translating
// a master therefore changes nothing; scaling or slanting it can.
//
// Ties keep the original order and start, so already compatible masters come
// back unchanged. Nothing when the contour counts differ or some contour of
// a has no structurally matching contour left in b.
struct MasterMatch {
    Outline outline;                // b, reordered and with repaired starts
    std::vector<std::size_t> order; // order[i] is the contour of b now at i
    std::vector<std::size_t> rotated, reversed; // positions in outline
};
std::optional<MasterMatch> match_masters(const Outline &a, const Outline &b);

// (1 - t) a + t b control by control. Nothing when the structure differs.
std::optional<Outline> interpolate(const Outline &a, const Outline &b, const Rational &t);

// The instances t = k / steps, k = 0..steps, whose contours are not proved
// simple and disjoint: kinks and crossings that appear between masters.
std::vector<Rational> unsafe_instances(const Outline &a, const Outline &b, unsigned steps = 16);

// The double point of a cubic inside [0,1], found in closed form: a cubic
// crosses itself at most once. loop gives parameters s < u with
// evaluate(segment, s) == evaluate(segment, u); cusp gives s == u where the
// derivative vanishes. The parameters are exact when exact is true and
// otherwise enclosed within tolerance, and the point lies in the box
// lower..upper. collinear marks a cubic whose controls lie on one line, which
// may run back over itself; its overlap is not described. Lines and
// quadratics give none.
struct SelfIntersection {
    enum class Kind { none, loop, cusp, collinear };
    Kind kind = Kind::none;
    std::array<Rational, 2> s{}, u{}; // lower and upper bounds
    Point lower, upper;
    bool exact = false;
};
const char *name(SelfIntersection::Kind kind);
SelfIntersection self_intersection(const Segment &segment, const Rational &tolerance = Rational(1, 1 << 20));

// Exact hazards along the whole interpolation path (1 - t) a + t b, t in
// [0,1]. unsafe_instances samples a few instances; these checks cover every
// t, because each quantity is a polynomial of degree at most two in t.
//   area_zero: the signed area of a contour vanishes at the listed t, so the
//     contour collapses or turns inside out; no t means zero area throughout.
//   control_collapse: two consecutive controls of a segment coincide at t,
//     their difference reversing direction, which makes a loop or a kink.
//     segment is the segment index.
//   smoothness_lost: a node smooth (G1) in both masters is a corner for every
//     t strictly between them, since the tangents turn by different amounts.
//     segment is the node index (the start of that segment).
//   cusp: at such a node the tangents point against each other at the listed t.
//   cubic_cusp: an interior cusp (B_t'(s) = 0 for s in [0,1]) forms on cubic
//     segment at the listed t (empty when present throughout (0,1)).
//   cubic_loop: cubic segment has an interior self-intersection loop on part
//     of (0,1); at lists the transition times in (0,1) where the loop enters
//     or leaves [0,1] (empty when present throughout (0,1)).
// Times are exact or enclosed within tolerance, and lie strictly inside (0,1).
// Nothing when the masters are not compatible.
enum class HazardKind { area_zero, control_collapse, smoothness_lost, cusp, cubic_cusp, cubic_loop };
struct Hazard {
    HazardKind kind{};
    std::size_t contour = 0, segment = 0;
    Roots at;
};
// Stable lowercase names, as in the list above, for reports and json.
const char *name(HazardKind kind);

std::optional<std::vector<Hazard>> interpolation_hazards(const Outline &a, const Outline &b,
                                                         const Rational &tolerance = Rational(1, 1 << 20));

// Truetype point lists. The first point is always the on-curve start of the
// first segment. An on-curve point between two quadratics is left implied
// when it is the midpoint of their controls. from_truetype_points reads such
// a list back, inserting implied points, and reproduces the contour.
struct OutlinePoint {
    Point point;
    bool on_curve = true;
    friend bool operator==(const OutlinePoint &, const OutlinePoint &) = default;
};
std::vector<OutlinePoint> truetype_points(const Contour &contour);
Contour from_truetype_points(const std::vector<OutlinePoint> &points);

// Per-node exact geometry telemetry for a contour. Node i sits at the start of
// segment i, joining the preceding segment to segment i.
struct NodeMetric {
    std::size_t contour = 0, segment = 0;
    Point position;
    Join join = Join::corner;
    double turn_angle_deg = 0.0; // Signed exterior turn in [-180, 180] degrees.
    double curvature_in = 0.0;
    double curvature_out = 0.0;
    double handle_in = 0.0;
    double handle_out = 0.0;
};
std::vector<NodeMetric> contour_metrics(const Contour &contour, std::size_t contour_index = 0);

// Filled horizontal intervals [x0, x1] along the scanline y under the nonzero
// fill rule, derived from exact crossings(). Useful for measuring stem widths
// and counter openings at any height.
struct HorizontalSpan {
    double x0 = 0.0, x1 = 0.0;
};
std::vector<HorizontalSpan> horizontal_spans(const Outline &outline, const Rational &y,
                                             const Rational &tolerance = Rational(1, 1 << 16));

// Aggregated geometric diagnostics for an outline: per-node metrics, off-node
// extrema, inflections, cubic self-intersections, bounds, mass properties, and
// certified perimeter.
struct OutlineDiagnostics {
    std::vector<NodeMetric> nodes;
    std::vector<Point> off_node_extrema;
    std::vector<Point> inflections;
    std::vector<Point> self_intersections;
    std::size_t g2_count = 0, smooth_count = 0, corner_count = 0, cusp_count = 0;
    std::optional<Bounds> bbox;
    std::optional<MassProperties> mass;
    LengthInterval perimeter{};
};
OutlineDiagnostics diagnose(const Outline &outline, const Rational &tolerance = Rational(1, 1 << 16));

// Exact rational signed area of a closed contour or outline via Green's
// theorem (positive for counterclockwise, negative for clockwise).
Rational signed_area(const Contour &contour);
Rational signed_area(const Outline &outline);

// Exact intersections of an outline with the oriented line origin + s * dir,
// sorted by s. Computed by exact rational similarity transform to y = 0 and
// polynomial root isolation. direction is +1 where the outline crosses from the
// right of dir to the left, -1 from left to right, and 0 on a tangent touch.
struct RayCrossing {
    std::size_t contour = 0, segment = 0;
    Rational t_lower{}, t_upper{}, s_lower{}, s_upper{};
    int direction = 0;
};
std::vector<RayCrossing> ray_crossings(const Outline &outline, const Point &origin, const Point &direction,
                                       const Rational &tolerance = Rational(1, 1 << 20));

// Exact intersections of an outline with the vertical line at coordinate x,
// sorted by y (equivalent to ray_crossings(outline, {x, 0}, {0, 1})).
std::vector<RayCrossing> vertical_crossings(const Outline &outline, const Rational &x,
                                            const Rational &tolerance = Rational(1, 1 << 20));

// Filled vertical intervals [y0, y1] along the vertical line x under the
// nonzero fill rule, derived from exact vertical_crossings().
struct VerticalSpan {
    double y0 = 0.0, y1 = 0.0;
};
std::vector<VerticalSpan> vertical_spans(const Outline &outline, const Rational &x,
                                         const Rational &tolerance = Rational(1, 1 << 16));

// Certified inverse arc-length: encloses the parameter t in [0,1] where the
// arc length of subsegment(segment, 0, t) equals target_length, within an
// interval of width at most tolerance. Returns nothing for an out-of-range
// target or if existence or the requested width cannot be certified.
std::optional<std::array<Rational, 2>> parameter_at_arc_length(const Segment &segment,
                                                               const Rational &target_length,
                                                               const Rational &tolerance = Rational(1, 1024));

// Samples approximately uniform arc-length positions along a closed
// contour, starting at contour.front().front().
std::vector<Point> sample_by_arc_length(const Contour &contour, std::size_t count,
                                        const Rational &tolerance = Rational(1, 1024));

// Rational fill measures of the inputs and the constructed intersection.
// Curved intersections inherit combine's approximation. Missing when a
// measure is unresolved or the frames disagree. Two empty fills score 1.
struct OverlapMetrics {
    Rational area_a{}, area_b{};
    Rational intersection_area{}, union_area{}, symmetric_difference_area{};
    double iou = 0.0;
    double dice = 0.0;
};
std::optional<OverlapMetrics> overlap_metrics(const Outline &a, const Outline &b,
                                              const Rational &tolerance = Rational(1, 1024));

} // namespace glyphometry
