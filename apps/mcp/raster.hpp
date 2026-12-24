#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stop_token>
#include <vector>

namespace glyphometry::mcp {

struct Vec2 {
    double x{}, y{};
};

// A line, quadratic or cubic in floating point.
struct Curve {
    std::array<Vec2, 4> p{};
    std::uint8_t n{}; // control points in use, from 2 to 4
};

using Path = std::vector<Curve>;

// A line that crosses pixel rows, stored from its top end.
struct Edge {
    double ymin{}, ymax{}, x_at_ymin{}, dx_dy{};
    int dir{};
};

// The edges of a glyph in pixels with y down, sorted by their top. The x
// coordinates are relative to the glyph origin.
struct EdgeList {
    std::vector<Edge> edges;
    double min_x{}, max_x{}, max_y{};
};

// Flattens curves in font units to an eighth of a pixel. The x bounds are the
// ones of the paths in font units.
EdgeList flatten(const std::vector<Path> &paths, double min_x, double max_x, double scale, double baseline);

// A gray image that starts white.
class Canvas {
  public:
    Canvas(int width, int height);

    // Darkens a whole row or column to at least this shade. Lines outside the
    // image are skipped.
    void horizontal_line(double y, float shade);
    void vertical_line(double x, float shade);

    // Paints edges black with the nonzero rule at a horizontal position.
    void fill(const EdgeList &glyph, double x, const std::stop_token &stop);

    // Rows from the top, 0 for black and 255 for white.
    std::vector<std::uint8_t> pixels() const;

  private:
    struct Crossing {
        double x;
        int dir;
    };

    int width_, height_;
    std::vector<float> light_;
    std::size_t crossings_used_ = 0;

    float &at(int x, int y);
    // Adds the covered part of each pixel of a row between two crossings.
    static void cover(std::vector<double> &row, int first, double from, double to, double weight);
};

} // namespace glyphometry::mcp
