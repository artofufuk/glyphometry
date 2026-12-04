#include "measure_fixtures.hpp"
#include <glyphometry/font.hpp>
#include <algorithm>
#include <filesystem>
#include <iostream>

namespace {
using namespace measure_examples;

void equal(const WindingMoments &m, std::array<Rational, 6> v, const char *what) {
    require(m.area == v[0] && m.moment_x == v[1] && m.moment_y == v[2] && m.moment_xx == v[3] &&
                m.moment_xy == v[4] && m.moment_yy == v[5],
            what);
}

Outline reversed(Outline o) {
    for (auto &c : o.contours) {
        std::reverse(c.begin(), c.end());
        for (auto &s : c)
            std::reverse(s.begin(), s.end());
    }
    return o;
}

Outline moved(Outline o, const Rational &a, const Rational &b) {
    for (auto &c : o.contours)
        for (auto &s : c)
            for (auto &p : s) {
                p.x += a;
                p.y += b;
            }
    return o;
}

void rectangles() {
    const auto r = shape({rect(0, 0, 2, 3)});
    equal(winding_moments(r), {6, 6, 9, 8, 9, 18}, "rectangle moments");
    equal(winding_moments(reversed(r)), {-6, -6, -9, -8, -9, -18}, "clockwise rectangle");
    // The overlap [1,2] x [0,3] has winding 2 and counts twice.
    const auto twice = winding_moments(shape({rect(0, 0, 2, 3), rect(1, 0, 3, 3)}));
    require(twice.area == 12 && twice.moment_x == 18, "overlap weighted by winding");
    equal(winding_moments(Outline{}), {0, 0, 0, 0, 0, 0}, "empty outline");
}

// Parabolic segment over the chord from (0,0) to (2,0) with apex height 1.
Outline parabola(bool cubic) {
    Contour c{{{0, 0}, {2, 0}}};
    if (cubic)
        c.push_back({{2, 0}, {Rational(4, 3), Rational(4, 3)}, {Rational(2, 3), Rational(4, 3)}, {0, 0}});
    else
        c.push_back({{2, 0}, {1, 2}, {0, 0}});
    return shape({c});
}

void curves() {
    const auto q = winding_moments(parabola(false));
    // Archimedes: area 2/3 of the triangle; centroid height 2/5 of the apex.
    require(q.area == Rational(4, 3), "parabolic area");
    require(q.moment_x == Rational(4, 3) && q.moment_y == Rational(8, 15), "parabolic first moments");
    // x^2: integral of x^2 (2x - x^2) over [0,2]; y^2: integral of (2x - x^2)^3 / 3.
    require(q.moment_xx == Rational(8, 5) && q.moment_yy == Rational(32, 105), "parabolic second moments");
    require(q.moment_xy == Rational(8, 15), "parabolic product moment");
    // Degree elevation leaves the curve, and hence every integral, unchanged.
    require(winding_moments(parabola(true)) == q, "degree elevated cubic");
}

void parallel_axes() {
    const auto o = shape({rect(-1, 2, 3, 4), parabola(true).contours[0]});
    const auto m = winding_moments(o);
    const Rational a(7, 3), b(-5, 2);
    const auto t = winding_moments(moved(o, a, b));
    require(t.area == m.area, "translated area");
    require(t.moment_x == m.moment_x + a * m.area && t.moment_y == m.moment_y + b * m.area,
            "translated first moments");
    require(t.moment_xx == m.moment_xx + 2 * a * m.moment_x + a * a * m.area, "translated x^2");
    require(t.moment_yy == m.moment_yy + 2 * b * m.moment_y + b * b * m.area, "translated y^2");
    require(t.moment_xy == m.moment_xy + b * m.moment_x + a * m.moment_y + a * b * m.area, "translated xy");
}

void invalid_inputs() {
    bool thrown = false;
    try {
        (void)winding_moments(shape({Contour{{{0, 0}, {1, 0}}, {{1, 1}, {0, 0}}}}));
    } catch (const std::invalid_argument &) {
        thrown = true;
    }
    require(thrown, "open contour rejected");
}

// Dejavu sans 2.35 gid 152 has clockwise filled contours and a
// counterclockwise counter, so its windings are 0 or -1. The pinned fill
// values come from the independent Boole rule check in natural_moments.
void pinned_glyph(const char *path) {
    const Font font{std::filesystem::path(path)};
    const auto outline = font.outline(152);
    const auto m = winding_moments(outline);
    require(m.area == Rational(-10417531, 12) && m.moment_x == Rational(-83963751221LL, 120) &&
                m.moment_y == Rational(-29256087891LL, 40),
            "glyph moments differ from the pinned fill");
    Outline empty;
    empty.units_per_em = outline.units_per_em;
    const auto r = run(outline, empty).regions[0];
    contains(r.area, -m.area);
    contains(r.moment_x, -m.moment_x);
    contains(r.moment_y, -m.moment_y);
    // The second moments give a positive definite inertia tensor about the centroid.
    const Rational cxx = -m.moment_xx + m.moment_x * m.moment_x / m.area;
    const Rational cyy = -m.moment_yy + m.moment_y * m.moment_y / m.area;
    const Rational cxy = -m.moment_xy + m.moment_x * m.moment_y / m.area;
    require(cxx > 0 && cyy > 0 && cxx * cyy > cxy * cxy, "central second moments");
    const auto f = fill_moments(outline);
    require(f.stop == FillStop::complete, "glyph fill certificate");
    require(f.face_winding == std::vector<int>({0, -1, -1, -1}) && f.parent[0] == 1, "glyph faces");
    require(f.moments.area == -m.area && f.moments.moment_x == -m.moment_x &&
                f.moments.moment_xx == -m.moment_xx && f.moments.moment_yy == -m.moment_yy,
            "glyph fill moments");
}
void filled(const Outline &o, FillStop stop, Rational area = 0, std::vector<int> faces = {}) {
    const auto f = fill_moments(o);
    require(f.stop == stop, "fill certificate stop");
    if (stop != FillStop::complete)
        return;
    require(f.moments.area == area, "exact fill area");
    require(f.face_winding == faces, "face windings");
}

void fills() {
    const auto inner = rect(1, 1, 3, 3);
    // Same orientation: winding 2 inside, but the fill counts it once.
    filled(shape({rect(0, 0, 4, 4), inner}), FillStop::complete, 16, {1, 2});
    // The independent cell measure agrees where winding moments count 20.
    exact(run(shape({rect(0, 0, 4, 4), inner})).regions[0].area, 16);
    filled(shape({rect(0, 0, 4, 4), reversed(shape({inner})).contours[0]}), FillStop::complete, 12, {1, 0});
    // Island in a hole, all clockwise reversed: windings -1, 0, -1.
    const auto nest = reversed(shape({rect(0, 0, 6, 6), reversed(shape({rect(1, 1, 5, 5)})).contours[0],
                                      rect(2, 2, 4, 4)}));
    filled(nest, FillStop::complete, 24, {-1, 0, -1});
    // A curved contour with a winding 2 face.
    const auto lens = moved(parabola(false), 1, 1);
    const auto f = fill_moments(shape({rect(0, 0, 4, 4), lens.contours[0]}));
    require(f.stop == FillStop::complete && f.face_winding == std::vector<int>{1, 2} && f.parent[1] == 0,
            "nested curve faces");
    require(f.moments == winding_moments(shape({rect(0, 0, 4, 4)})), "nested curve fill");
    filled(parabola(false), FillStop::complete, Rational(4, 3), {1});
    filled(shape({rect(0, 0, 2, 2), rect(1, 1, 3, 3)}), FillStop::contours_meet);
    filled(shape({rect(0, 0, 1, 1), rect(1, 1, 2, 2)}), FillStop::contours_meet);
    filled(shape({polygon({{0, 0}, {2, 2}, {2, 0}, {0, 2}})}), FillStop::not_simple);
    filled(shape({Contour{{{0, 0}, {1, 0}}, {{1, 1}, {0, 0}}}}), FillStop::invalid_outline);
}
} // namespace

int main(int argc, char **argv) {
    try {
        rectangles();
        curves();
        parallel_axes();
        invalid_inputs();
        fills();
        if (argc > 1)
            pinned_glyph(argv[1]);
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
