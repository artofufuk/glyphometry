#include "raster.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace glyphometry::mcp {
namespace {

constexpr std::size_t max_edges = 65536, max_crossings = 4000000;
constexpr int max_depth = 10;
constexpr int rows_per_pixel = 8;
constexpr double flatness = 0.125;
// A curve is flat enough when its second differences stay below this.
constexpr double bend_limit = (4.0 * flatness) * (4.0 * flatness);

Vec2 middle(Vec2 a, Vec2 b) { return {0.5 * (a.x + b.x), 0.5 * (a.y + b.y)}; }

class Flattener {
  public:
    explicit Flattener(std::vector<Edge> &edges) : edges_(edges) {}

    void line(Vec2 a, Vec2 b) {
        if (a.y == b.y)
            return;
        if (edges_.size() >= max_edges)
            throw std::runtime_error("flattened edge limit exceeded");
        if (b.y > a.y)
            edges_.push_back({a.y, b.y, a.x, (b.x - a.x) / (b.y - a.y), 1});
        else
            edges_.push_back({b.y, a.y, b.x, (a.x - b.x) / (a.y - b.y), -1});
    }

    void quadratic(Vec2 p0, Vec2 p1, Vec2 p2, int depth = 0) {
        const double dx = p0.x - 2.0 * p1.x + p2.x, dy = p0.y - 2.0 * p1.y + p2.y;
        if (depth >= max_depth || dx * dx + dy * dy <= bend_limit)
            return line(p0, p2);
        const Vec2 q0 = middle(p0, p1), q1 = middle(p1, p2), m = middle(q0, q1);
        quadratic(p0, q0, m, depth + 1);
        quadratic(m, q1, p2, depth + 1);
    }

    void cubic(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, int depth = 0) {
        const double ux = 3.0 * p1.x - 2.0 * p0.x - p3.x, uy = 3.0 * p1.y - 2.0 * p0.y - p3.y;
        const double vx = 3.0 * p2.x - p0.x - 2.0 * p3.x, vy = 3.0 * p2.y - p0.y - 2.0 * p3.y;
        if (depth >= max_depth || std::max(ux * ux + uy * uy, vx * vx + vy * vy) <= bend_limit)
            return line(p0, p3);
        const Vec2 p01 = middle(p0, p1), p12 = middle(p1, p2), p23 = middle(p2, p3);
        const Vec2 p012 = middle(p01, p12), p123 = middle(p12, p23), m = middle(p012, p123);
        cubic(p0, p01, p012, m, depth + 1);
        cubic(m, p123, p23, p3, depth + 1);
    }

  private:
    std::vector<Edge> &edges_;
};

} // namespace

EdgeList flatten(const std::vector<Path> &paths, double min_x, double max_x, double scale, double baseline) {
    EdgeList out;
    out.min_x = min_x * scale;
    out.max_x = max_x * scale;
    Flattener flattener(out.edges);
    const auto to_pixels = [&](Vec2 p) -> Vec2 { return {p.x * scale, baseline - p.y * scale}; };
    for (const auto &path : paths)
        for (const auto &curve : path) {
            const Vec2 a = to_pixels(curve.p[0]), b = to_pixels(curve.p[1]);
            if (curve.n == 2)
                flattener.line(a, b);
            else if (curve.n == 3)
                flattener.quadratic(a, b, to_pixels(curve.p[2]));
            else
                flattener.cubic(a, b, to_pixels(curve.p[2]), to_pixels(curve.p[3]));
        }
    std::sort(out.edges.begin(), out.edges.end(), [](const Edge &a, const Edge &b) { return a.ymin < b.ymin; });
    for (const Edge &e : out.edges)
        out.max_y = std::max(out.max_y, e.ymax);
    return out;
}

Canvas::Canvas(int width, int height)
    : width_(width), height_(height), light_(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 1.0f) {}

float &Canvas::at(int x, int y) {
    return light_[static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x)];
}

void Canvas::horizontal_line(double y, float shade) {
    const int row = static_cast<int>(std::lround(y));
    if (row < 0 || row >= height_)
        return;
    for (int x = 0; x < width_; ++x)
        at(x, row) = std::min(at(x, row), shade);
}

void Canvas::vertical_line(double x, float shade) {
    const int column = static_cast<int>(std::lround(x));
    if (column < 0 || column >= width_)
        return;
    for (int y = 0; y < height_; ++y)
        at(column, y) = std::min(at(column, y), shade);
}

void Canvas::cover(std::vector<double> &row, int first, double from, double to, double weight) {
    const int end = first + static_cast<int>(row.size());
    from = std::clamp(from, static_cast<double>(first), static_cast<double>(end));
    to = std::clamp(to, static_cast<double>(first), static_cast<double>(end));
    if (to <= from)
        return;
    const auto add = [&](int pixel, double part) {
        if (pixel < end)
            row[static_cast<std::size_t>(pixel - first)] += part;
    };
    const int left = static_cast<int>(std::floor(from)), right = static_cast<int>(std::floor(to));
    if (left == right)
        return add(left, (to - from) * weight);
    add(left, (static_cast<double>(left + 1) - from) * weight);
    for (int pixel = left + 1; pixel < right; ++pixel)
        add(pixel, weight);
    add(right, (to - static_cast<double>(right)) * weight);
}

void Canvas::fill(const EdgeList &glyph, double x, const std::stop_token &stop) {
    const auto &edges = glyph.edges;
    if (edges.empty())
        return;
    const int left = std::clamp(static_cast<int>(std::floor(glyph.min_x + x)) - 1, 0, width_ - 1);
    const int right = std::clamp(static_cast<int>(std::ceil(glyph.max_x + x)) + 1, 0, width_ - 1);
    const int top = std::clamp(static_cast<int>(std::floor(edges.front().ymin)), 0, height_ - 1);
    const int bottom = std::clamp(static_cast<int>(std::floor(glyph.max_y)), 0, height_ - 1);

    constexpr double weight = 1.0 / static_cast<double>(rows_per_pixel);
    std::vector<double> coverage(static_cast<std::size_t>(right - left + 1));
    std::vector<std::size_t> active;
    std::vector<Crossing> crossings;
    std::size_t next = 0;
    for (int row = top; row <= bottom; ++row) {
        if ((row & 15) == 0 && stop.stop_requested())
            throw std::runtime_error("proof cancelled");
        std::fill(coverage.begin(), coverage.end(), 0.0);
        for (int sample = 0; sample < rows_per_pixel; ++sample) {
            const double y = static_cast<double>(row) + (static_cast<double>(sample) + 0.5) * weight;
            for (; next < edges.size() && edges[next].ymin <= y; ++next)
                active.push_back(next);
            std::erase_if(active, [&](std::size_t i) { return edges[i].ymax <= y; });

            crossings.clear();
            for (const auto i : active)
                crossings.push_back({x + edges[i].x_at_ymin + (y - edges[i].ymin) * edges[i].dx_dy, edges[i].dir});
            crossings_used_ += crossings.size();
            if (crossings_used_ > max_crossings)
                throw std::runtime_error("raster complexity limit exceeded");
            std::sort(crossings.begin(), crossings.end(), [](const auto &a, const auto &b) { return a.x < b.x; });

            int winding = 0;
            double span_start = 0.0;
            for (const auto &crossing : crossings) {
                const int before = winding;
                winding += crossing.dir;
                if (before == 0)
                    span_start = crossing.x;
                else if (winding == 0)
                    cover(coverage, left, span_start, crossing.x, weight);
            }
        }
        for (int column = left; column <= right; ++column)
            if (const double a = coverage[static_cast<std::size_t>(column - left)]; a > 0.0)
                at(column, row) *= static_cast<float>(1.0 - std::min(a, 1.0));
    }
}

std::vector<std::uint8_t> Canvas::pixels() const {
    std::vector<std::uint8_t> out;
    out.reserve(light_.size());
    for (const float light : light_)
        out.push_back(static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(light * 255.0f)), 0, 255)));
    return out;
}

} // namespace glyphometry::mcp
