#pragma once

// Exact outline operations for font tools. Every function works in rationals
// on lines, quadratics and cubics in the glyph frame, x right and y up.

#include <glyphometry/components.hpp>
#include <glyphometry/measure.hpp>

#include <optional>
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

// Applies the affine map to every control. Bezier curves commute with affine
// maps, so the result is exactly the mapped outline.
Outline transformed(const Outline &outline, const Affine &map);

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

// How the tangents meet at the end of segment i and the start of segment
// i + 1, cyclically. A zero end derivative uses the nearest distinct control.
enum class Join { smooth, corner, cusp };
std::vector<Join> joins(const Contour &contour);

// Parameters in (0,1) where x or y of the segment has a local extreme, sorted
// and distinct. Extremes at irrational parameters are counted in irrational.
struct Extrema {
    std::vector<Rational> parameters;
    std::size_t irrational = 0;
};
Extrema extrema(const Segment &segment);

// Splits every segment at its rational interior extremes, so that each
// remaining extreme lies on a node. unresolved counts irrational extremes.
struct ExtremaSplit {
    Contour contour;
    std::size_t added = 0, unresolved = 0;
};
ExtremaSplit with_extrema(const Contour &contour);

// Arc length enclosed between the chord and the control polygon length of
// adaptive subdivisions, with square roots bounded by rationals. The width is
// at most tolerance unless the depth limit is reached; the interval is valid
// either way.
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

} // namespace glyphometry
