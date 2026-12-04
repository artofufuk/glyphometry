#pragma once

// Exact outline operations for font tools. Every function works in rationals
// on lines, quadratics and cubics in the glyph frame, x right and y up.

#include <glyphometry/components.hpp>
#include <glyphometry/measure.hpp>

#include <optional>
#include <utility>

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

} // namespace glyphometry
