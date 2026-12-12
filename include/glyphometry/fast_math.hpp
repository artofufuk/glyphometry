#pragma once

// Floating point outline queries for interactive use, such as hit testing
// while the pointer moves. A FastOutline keeps the exact outline beside a
// double copy. Results are floating point unless stated otherwise; contains
// is exact.

#include <glyphometry/geometry.hpp>

#include <array>
#include <atomic>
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
    // Requires closed, continuous contours and absolute coordinate
    // values at most 1e150. Use winding_at directly for larger values.
    explicit FastOutline(Outline outline);

    const Outline &exact() const { return exact_; }

    // xmin, ymin, xmax, ymax of the curves, not of the controls.
    std::optional<std::array<double, 4>> bounds() const;

    // Subdivision rejects control boxes away from the query. Ambiguous
    // points go to rational winding. Points on the trace return false.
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
    // sampled at pixel centers). Empty on invalid arguments, more than
    // 16,777,216 samples, nonrepresentable results or an empty outline.
    std::vector<float> render_sdf(double xmin, double ymin, double xmax, double ymax,
                                  int width, int height) const;

    // x positions where the outline meets the horizontal line at y, sorted.
    std::vector<double> crossings(double y) const;

    // How often contains needed the exact fallback, for profiling.
    std::size_t exact_fallbacks() const { return fallbacks_.load(); }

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
    // Copies have independent profiling counters. Concurrent const
    // queries need no ordering between their geometric results.
    struct Counter {
        std::atomic<std::size_t> value{0};
        Counter() = default;
        Counter(const Counter &other) : value(other.load()) {}
        Counter &operator=(const Counter &other) {
            value.store(other.load(), std::memory_order_relaxed);
            return *this;
        }
        std::size_t load() const { return value.load(std::memory_order_relaxed); }
    };
    mutable Counter fallbacks_;
    std::optional<bool> membership(double x, double y) const;
};

} // namespace glyphometry
