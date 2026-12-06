#pragma once

// Floating point outline queries for interactive use, such as hit testing
// while the pointer moves. A FastOutline keeps the exact outline beside a
// double copy. Results are floating point unless stated otherwise; contains
// is exact.

#include <glyphometry/geometry.hpp>

#include <array>
#include <optional>
#include <vector>

namespace glyphometry {

struct FastPoint {
    double x = 0, y = 0;
};

struct FastNearest {
    std::size_t contour = 0, segment = 0;
    double t = 0, distance = 0;
    FastPoint point;
};

class FastOutline {
public:
    explicit FastOutline(Outline outline);

    const Outline &exact() const { return exact_; }

    // xmin, ymin, xmax, ymax of the curves, not of the controls.
    std::optional<std::array<double, 4>> bounds() const;

    // Nonzero fill test. Decided in floating point when every crossing of
    // the test ray is clear of nodes and tangencies by a margin, otherwise by
    // the exact winding of the stored outline at the same point. The answer
    // for a point on the outline is false.
    bool contains(double x, double y) const;

    // Nearest point by the roots of the derivative of the squared distance
    // on each segment. Accurate to about 1e-9 of the glyph size.
    std::optional<FastNearest> nearest(double x, double y) const;

    // Signed distance to the outline: negative inside the nonzero fill (using
    // the exact contains sign), positive outside, zero on the outline.
    // Nothing on an empty outline or non-finite coordinates.
    std::optional<double> signed_distance(double x, double y) const;

    // Renders an exact-sign signed distance field into a row-major float
    // buffer of size width * height (row 0 at ymax, row height - 1 at ymin,
    // sampled at pixel centers). Empty on invalid arguments or empty outline.
    std::vector<float> render_sdf(double xmin, double ymin, double xmax, double ymax,
                                  int width, int height) const;

    // x positions where the outline meets the horizontal line at y, sorted.
    std::vector<double> crossings(double y) const;

    // How often contains needed the exact fallback, for profiling.
    std::size_t exact_fallbacks() const { return fallbacks_; }

private:
    struct Piece {
        std::array<FastPoint, 4> p;
        unsigned degree;
        std::array<double, 4> x, y; // power coefficients, constant first
        double xmin, ymin, xmax, ymax; // control box
    };
    Outline exact_;
    std::vector<std::vector<Piece>> contours_;
    double scale_ = 1;
    bool has_box_ = false;
    double xmin_ = 0, ymin_ = 0, xmax_ = 0, ymax_ = 0;
    mutable std::size_t fallbacks_ = 0;
};

} // namespace glyphometry
