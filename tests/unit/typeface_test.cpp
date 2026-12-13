#include <glyphometry/font.hpp>
#include <glyphometry/typeface.hpp>
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
void check(bool ok, const char *what) {
    if (!ok)
        throw std::runtime_error(what);
}

template<class F>
void reject(F f) {
    try {
        f();
    } catch (const std::exception &) {
        return;
    }
    throw std::runtime_error("Unexpected successful compilation");
}

// Independent de Casteljau evaluation, with no power basis conversion.
Point point(Segment s, const Rational &t) {
    while (s.size() > 1) {
        for (std::size_t i = 1; i < s.size(); ++i)
            s[i - 1] = {(1 - t) * s[i - 1].x + t * s[i].x, (1 - t) * s[i - 1].y + t * s[i].y};
        s.pop_back();
    }
    return s.front();
}

Rational distance2(const Point &a, const Point &b) {
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
}

void check_cubic() {
    const Segment arc{{0, 0}, {0, 730}, {541, 703}, {600, 0}};
    Letter letter{79, 660, {}};
    letter.outline.contours = {{arc, {arc.back(), arc.front()}}};
    const TypefaceOptions opts{"Arch", "Arch-Regular", 1000, 800, -200, 1};
    const auto file = compile_typeface(opts, {&letter, 1});
    const auto path = Font(file.bytes).outline(1).contours.at(0);
    const auto n = path.size() - 1;
    const auto &r = file.letters.at(0);
    const auto &e = r.error;
    check(n > 1 && path.back() == letter.outline.contours[0][1], "Unexpected arc partition");
    check(r.pieces == n + 1 && r.segments == 2 && e.lower2 > 0 && e.lower2 <= e.upper2 && e.upper2 <= 1,
          "Invalid peak interval");
    // Closed seven-node Newton-Cotes integrates through degree seven.
    // The squared residual has degree at most six on each piece.
    constexpr int weights[] = {41, 216, 27, 272, 27, 216, 41};
    Rational sum{};
    for (std::size_t i = 0; i < n; ++i) {
        for (unsigned k = 0; k <= 6; ++k) {
            const auto d = distance2(point(arc, Rational(i * 6 + k, n * 6)), point(path[i], Rational(k, 6)));
            check(d <= e.upper2, "Sample exceeds peak bound");
            sum += weights[k] * d;
        }
    }
    check(sum / (840 * n * 2) == e.mean2, "Incorrect mean squared distance");
    check(e.contour == 0 && e.segment == 0 && e.parameter >= 0 && e.parameter <= 1, "Invalid witness");
    const auto i = std::min(n - 1, (e.parameter * n).convert_to<std::size_t>());
    check(distance2(point(arc, e.parameter), point(path[i], e.parameter * n - i)) == e.lower2,
          "Witness does not attain lower bound");
}

void check_translation() {
    TypefaceOptions o{"Test", "Test-Regular", 1000, 800, -200, Rational(1, 4)};
    const Rational x(1, 4);
    Point a{x, 0}, b{x, 400}, c{x + 200, 400}, d{x + 200, 0};
    Letter l{0x10001, 240, {}};
    l.outline.contours = {{{a, b}, {b, c}, {c, d}, {d, a}}};
    std::vector<Letter> input{l, {32, 200, {}}};
    const auto result = compile_typeface(o, input);
    const auto &r = result.letters.at(1);
    check(r.scalar == l.scalar && r.source_area == -80000 && r.output_area == r.source_area, "Area changed");
    check(r.fill_change_upper == 200, "Two strips of width 1/4 and height 400");
    check(r.error.mean2 == Rational(1, 16) && r.error.upper2 == r.error.mean2 && r.error.lower2 == r.error.mean2,
          "Constant displacement");
    std::reverse(input.begin(), input.end());
    check(compile_typeface(o, input).bytes == result.bytes, "Input order leaked into output");
    o.tolerance = Rational(1, 5);
    reject([&] { (void)compile_typeface(o, input); });
    o.tolerance = 1;
    input.push_back(l);
    reject([&] { (void)compile_typeface(o, input); });
    input.pop_back();
    input.back().outline.contours[0].pop_back();
    reject([&] { (void)compile_typeface(o, input); });
    input.back().outline.contours = {{{a, b}, {b, a}}};
    reject([&] { (void)compile_typeface(o, input); });
}
} // namespace

int main() try {
    check_cubic();
    check_translation();
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
