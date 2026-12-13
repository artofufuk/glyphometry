// Reconstruct cubic residuals from values at thirds. No planner error
// estimates, derivative roots or floating-point comparisons are used here.
#include <glyphometry/font.hpp>
#include <glyphometry/truetype_plan.hpp>

#include <array>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using Cubic = std::array<Point, 4>;

Point middle(const Point &p, const Point &q) { return {(p.x + q.x) / 2, (p.y + q.y) / 2}; }

bool inside(const Point &p) { return p.x * p.x + p.y * p.y <= 1; }

// A tangent to the unit circle at an endpoint can have an exterior
// control at every subdivision depth. Bound the squared norm directly
// with its degree-six Bernstein coefficients in that case.
bool squared_inside(const Cubic &c) {
    constexpr int choose3[]{1, 3, 3, 1};
    constexpr int choose6[]{1, 6, 15, 20, 15, 6, 1};
    std::array<Rational, 7> sums{};
    for (unsigned i = 0; i < 4; ++i)
        for (unsigned j = 0; j < 4; ++j)
            sums[i + j] += choose3[i] * choose3[j] * (c[i].x * c[j].x + c[i].y * c[j].y);
    for (unsigned i = 0; i < 7; ++i)
        if (sums[i] > choose6[i])
            return false;
    return true;
}

bool certify(const Cubic &c, unsigned depth) {
    if (!inside(c[0]) || !inside(c[3]))
        return false;
    if ((inside(c[1]) && inside(c[2])) || squared_inside(c))
        return true;
    if (depth == 0)
        return false; // Inconclusive subdivisions are never accepted.
    const auto a = middle(c[0], c[1]), b = middle(c[1], c[2]), d = middle(c[2], c[3]);
    const auto left = middle(a, b), right = middle(b, d), mid = middle(left, right);
    return certify({c[0], a, left, mid}, depth - 1) && certify({mid, right, d, c[3]}, depth - 1);
}

Cubic difference(const Segment &source, std::size_t piece, std::size_t count, const Segment &encoded) {
    Cubic c;
    for (std::size_t i = 0; i < 4; ++i) {
        const auto p = evaluate(source, Rational(3 * piece + i, 3 * count));
        const auto q = evaluate(encoded, Rational(i, 3));
        c[i] = {p.x - q.x, p.y - q.y};
    }
    // Invert the degree-three Bernstein evaluation matrix at 0, 1/3, 2/3, 1.
    for (auto axis : {&Point::x, &Point::y}) {
        const Rational a = 27 * (c[1].*axis) - 8 * (c[0].*axis) - c[3].*axis;
        const Rational b = 27 * (c[2].*axis) - c[0].*axis - 8 * (c[3].*axis);
        c[1].*axis = (2 * a - b) / 18;
        c[2].*axis = (2 * b - a) / 18;
    }
    return c;
}

Rational rounded(const Rational &x) {
    const Rational shifted = x + Rational(1, 2);
    const Rational truncated(numerator(shifted) / denominator(shifted));
    return truncated > shifted ? truncated - 1 : truncated;
}

Point rounded(const Point &p) { return {rounded(p.x), rounded(p.y)}; }

struct Counts {
    std::size_t pieces{}, explicit_points{}, exact_midpoints{}, omitted{};
};

void replay(const Outline &source, const QuadraticPlan &plan, const TrueTypePlan &result, Counts &counts) {
    std::size_t range = 0, stored = 0, implied = 0;
    for (std::size_t i = 0; i < source.contours.size(); ++i) {
        const auto &points = result.masters.at(0).at(i);
        const auto &pieces = plan.masters.at(0).contours.at(i);
        // Decode with the planned degrees, retaining any line that snapped to a point.
        std::size_t cursor = 0;
        const auto node = [&]() {
            const auto &next = points.at(cursor == points.size() ? 0 : cursor);
            if (next.on_curve)
                return next.point;
            const auto &prev = points.at(cursor ? cursor - 1 : points.size() - 1);
            if (prev.on_curve)
                throw std::runtime_error("Missing adjacent handle");
            return middle(prev.point, next.point);
        };
        for (const auto &s : source.contours[i]) {
            const auto &r = plan.ranges.at(range++);
            for (std::size_t j = 0; j < r.count; ++j) {
                const auto k = r.first + j;
                const auto &current = pieces.at(k);
                const auto &prev = pieces.at(k ? k - 1 : pieces.size() - 1);
                if (current.size() == 3 && prev.size() == 3 &&
                    middle(rounded(prev[1]), rounded(current[1])) == rounded(current[0]))
                    ++counts.exact_midpoints;
                Segment q{node()};
                if (points.at(cursor).on_curve) {
                    if (q.front() != rounded(current.front()))
                        throw std::runtime_error("Unexpected on-curve point");
                    ++cursor;
                } else {
                    ++implied;
                }
                if (current.size() == 3) {
                    const auto &handle = points.at(cursor++);
                    if (handle.on_curve || handle.point != rounded(current[1]))
                        throw std::runtime_error("Unexpected handle");
                    q.push_back(handle.point);
                }
                q.push_back(node());
                if (!certify(difference(s, j, r.count, q), 20))
                    throw std::runtime_error("Could not certify one design unit");
                ++counts.pieces;
                counts.explicit_points += q.size() - 1;
            }
        }
        if (cursor != points.size())
            throw std::runtime_error("Unused stored point");
        stored += cursor;
    }
    if (stored != result.stored_points || implied != result.implied_points)
        throw std::runtime_error("Point count mismatch");
    counts.omitted += implied;
}

void run(const std::filesystem::path &path) {
    const Font font(path);
    Counts counts;
    for (std::size_t gid = 0; gid < font.glyph_count(); ++gid) try {
        const std::array originals{font.outline(static_cast<GlyphId>(gid))};
        const auto curves = quadratic_plan(originals, Rational(1, 4));
        const auto points = truetype_plan(originals, curves.plan.value(), 1);
        replay(originals[0], *curves.plan, points.plan.value(), counts);
    } catch (const std::exception &e) {
        throw std::runtime_error(path.filename().string() + " glyph " + std::to_string(gid) + " " + e.what());
    }
    std::cout << path.filename().string() << " glyphs=" << font.glyph_count() << " certified=" << counts.pieces
              << " explicit=" << counts.explicit_points << " exact=" << counts.explicit_points - counts.exact_midpoints
              << " planned=" << counts.explicit_points - counts.omitted << '\n';
}
} // namespace

int main(int argc, char **argv) try {
    if (argc < 2) {
        std::cerr << "usage: glyphometry-conversion-check static-font ...\n";
        return 2;
    }
    for (int i = 1; i < argc; ++i)
        run(argv[i]);
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
