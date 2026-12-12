#include <glyphometry/glyph_math.hpp>

#include <stdexcept>

namespace {
using namespace glyphometry;

Outline below(const Segment &arc, const Rational &bottom) {
    const Point a{arc.back().x, bottom}, b{arc.front().x, bottom};
    Outline result;
    result.contours = {{arc, {arc.back(), a}, {a, b}, {b, arc.front()}}};
    return result;
}

Outline rectangle(const Rational &x, const Rational &lo, const Rational &hi) {
    return below({{x, hi}, {x + 2, hi}}, lo);
}

void exact_gap(const Outline &left, const Outline &right, const Rational &gap, const Rational &height = 0) {
    const auto result = horizontal_distance(left, right);
    if (!result || result->lower != gap || result->upper != gap || result->y != height)
        throw std::runtime_error("incorrect separation at an isolated shared height");
}

void quadratic_contacts() {
    // x = qt, y = -(qt-p)^2. No dyadic subdivision reaches p/q.
    for (int q = 3; q <= 19; q += 2) {
        for (int p = 1; p < q; ++p) {
            const Segment quad{{0, -p * p}, {Rational(q, 2), p * (q - p)}, {q, -(q - p) * (q - p)}};
            const auto left = below(quad, -q * q);
            const auto right = rectangle(q + 3, 0, 2);
            exact_gap(left, right, q + 3 - p);
            exact_gap(reversed(left), reversed(right), q + 3 - p);
            exact_gap(below(elevate(quad), -q * q), right, q + 3 - p);
            exact_gap(right, left, p - (q + 5));
        }
    }
}

void cubic_contacts() {
    // y = -(3t-1)^2 (10-9t) has turns at 1/3 and 23/27. Only the
    // first can meet the bottom edge of the second outline.
    const auto cap = below({{0, -10}, {1, 13}, {2, -12}, {3, -4}}, -13);
    exact_gap(cap, rectangle(5, 0, 2), 4);
    exact_gap(reversed(cap), rectangle(5, 0, 2), 4);
    if (horizontal_distance(cap, rectangle(5, Rational(1, 1'000'003), 2)))
        throw std::runtime_error("disjoint heights have no horizontal gap");

    const Rational base(1, 7);
    const auto bottom = transformed(cap, {-1, 0, 0, Rational(-1, 11), 9, base});
    const auto top = transformed(cap, {1, 0, 0, Rational(1, 13), 0, base});
    exact_gap(top, bottom, 7, base);
    exact_gap(bottom, top, -7, base);

    // The horizontal segment reaches its rightmost point at t = 1/3.
    const auto flat = below({{3, 0}, {6, 0}, {0, 0}}, -2);
    exact_gap(flat, rectangle(7, 0, 1), 3);
}

void depth_limited_enclosure() {
    // x = t, y = t^3. The exact gap is 3 - cbrt(1/2). A depth
    // stop must retain the hull bound, even if no active pairs remain.
    const Segment curve{{0, 0}, {Rational(1, 3), 0}, {Rational(2, 3), 0}, {1, 1}};
    Outline left;
    left.contours = {{curve, {{1, 1}, {0, 1}}, {{0, 1}, {0, 0}}}};
    const Rational tiny(1, boost::multiprecision::cpp_int(1) << 640);
    const auto gap = horizontal_distance(left, rectangle(3, 0, Rational(1, 2)), tiny);
    if (!gap || gap->lower >= gap->upper || gap->upper - gap->lower > Rational(1, 1024))
        throw std::runtime_error("expected a nontrivial enclosure for an irrational gap");
    const Rational high = 3 - gap->lower, low = 3 - gap->upper;
    if (2 * high * high * high < 1 || 2 * low * low * low > 1)
        throw std::runtime_error("horizontal gap excludes the true value after a depth stop");
}
} // namespace

int main() {
    quadratic_contacts();
    cubic_contacts();
    depth_limited_enclosure();
}
