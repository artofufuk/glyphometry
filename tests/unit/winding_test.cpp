#include <glyphometry/fast_math.hpp>
#include <glyphometry/glyph_math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <thread>

namespace {
using namespace glyphometry;

void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

// The cubic is the graph of a function on [0,3]. Its three other
// sides are the line y=-10 and the two vertical closing edges.
Outline graph(int a, int b, int c, int d) {
    Outline o;
    o.contours = {
        {{{0, a}, {1, b}, {2, c}, {3, d}}, {{3, d}, {3, -10}}, {{3, -10}, {0, -10}}, {{0, -10}, {0, a}}}};
    return o;
}

void graphs() {
    const Rational epsilon(1, boost::multiprecision::cpp_int(1) << 120);
    for (const auto &[a, b, c, d] : std::array<std::array<int, 4>, 5>{
             {{-1, 1, -1, 1}, {3, -9, 9, -3}, {4, -2, -2, 4}, {1, 1, 1, 1}, {0, 4, 0, 0}}}) {
        auto o = graph(a, b, c, d);
        const FastOutline fast(o);
        auto reverse = o;
        auto &path = reverse.contours[0];
        std::reverse(path.begin(), path.end());
        for (auto &s : path)
            std::reverse(s.begin(), s.end());
        auto refined = o;
        const auto [first, second] = split(o.contours[0][0], Rational(2, 5));
        refined.contours[0][0] = second;
        refined.contours[0].insert(refined.contours[0].begin(), first);
        for (int i = 1; i < 32; ++i) {
            const Rational t(i, 32), u = 1 - t, x = 3 * t;
            const Rational y = a * u * u * u + 3 * b * t * u * u + 3 * c * t * t * u + d * t * t * t;
            for (int side : {-1, 0, 1}) {
                const Point q{x, y + side * epsilon};
                const std::optional<int> expected =
                    side == 0 ? std::nullopt : std::optional<int>(side < 0 ? -1 : 0);
                check(winding_at(o, q) == expected, "cubic graph");
                check(winding_at(refined, q) == expected, "subdivision");
                const auto w = winding_at(reverse, q);
                check(expected ? w == -*expected : !w, "orientation reversal");
            }
            // Both x and y are dyadic, hence exactly representable.
            const double px = x.convert_to<double>(), py = y.convert_to<double>();
            check(fast.contains(px, std::nextafter(py, -20)), "one ulp inside");
            check(!fast.contains(px, std::nextafter(py, 20)), "one ulp outside");
            check(fast.signed_distance(px, py) == 0, "on-trace distance");
        }
    }
}

void degeneracies() {
    Outline retraced;
    retraced.contours = {{{{0, 0}, {0, 0}, {2, 2}}, {{2, 2}, {2, 2}, {0, 0}}}};
    check(!winding_at(retraced, {1, 1}), "common irrational root");
    check(winding_at(retraced, {1, 0}) == 0, "retraced diagonal");
    Outline flat;
    flat.contours = {{{{0, 0}, {4, 0}, {0, 0}}}};
    check(winding_at(flat, {3, 0}) == 0, "inside control box but beyond curve");
    check(!winding_at(flat, {2, 0}), "stationary boundary");
    check(winding_at(flat, {1, 1}) == 0, "horizontal exterior");
}

void parallel_queries() {
    const FastOutline original(graph(-1, 1, -1, 1));
    auto clone = original;
    const auto query = [&] {
        for (int i = 0; i < 32; ++i) {
            check(!clone.contains(1.5, 0), "concurrent trace query");
            check(clone.contains(1.5, -2), "concurrent interior query");
        }
    };
    {
        std::jthread a(query), b(query), c(query), d(query);
    }
    check(clone.exact_fallbacks() >= 128 && !original.exact_fallbacks(), "independent counters");
}
} // namespace

int main() {
    graphs();
    degeneracies();
    parallel_queries();
}
