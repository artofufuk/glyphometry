#include "measure_fixtures.hpp"
#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <numbers>

namespace {
using namespace measure_examples;

template <class F> bool rejects(F f) {
    try {
        f();
    } catch (const std::invalid_argument &) {
        return true;
    }
    return false;
}

const Segment cubic{{0, 0}, {1, 3}, {3, -1}, {4, 2}};
const Segment quad{{0, 0}, {2, 4}, {4, 0}};

void curves() {
    require(evaluate(quad, Rational(1, 2)) == Point{2, 2}, "quadratic midpoint");
    require(tangent(quad, 0) == Point{4, 8} && tangent(quad, 1) == Point{4, -8}, "quadratic tangents");
    const Rational t(1, 3);
    const auto [left, right] = split(cubic, t);
    require(left.front() == cubic.front() && right.back() == cubic.back(), "split ends");
    require(left.back() == evaluate(cubic, t) && right.front() == left.back(), "split joint");
    for (const Rational u : {Rational(0), Rational(1, 4), Rational(3, 5), Rational(1)}) {
        require(evaluate(left, u) == evaluate(cubic, u * t), "left half reparametrized");
        require(evaluate(right, u) == evaluate(cubic, t + u * (1 - t)), "right half reparametrized");
        require(evaluate(subsegment(cubic, Rational(1, 5), Rational(7, 8)), u) ==
                    evaluate(cubic, Rational(1, 5) + u * Rational(27, 40)),
                "subsegment reparametrized");
    }
    const auto e = elevate(quad);
    require(e.size() == 4, "quadratic elevated to cubic");
    const auto line = elevate(Segment{{0, 0}, {3, 6}});
    require(line[1] == Point{Rational(3, 2), 3}, "line elevated to quadratic");
    for (const Rational u : {Rational(1, 7), Rational(1, 2), Rational(5, 6)}) {
        require(evaluate(e, u) == evaluate(quad, u), "elevation keeps the curve");
        require(evaluate(reversed(cubic), u) == evaluate(cubic, 1 - u), "reversal");
    }
    require(rejects([] { split(quad, 0); }) && rejects([] { evaluate(quad, 2); }) &&
                rejects([] { elevate(cubic); }) && rejects([] { evaluate(Segment{{0, 0}}, 0); }),
            "invalid curve arguments");
}

void directions() {
    const auto outer = rect(0, 0, 4, 4), hole = rect(1, 1, 3, 3);
    require(orientation(outer) == 1 && orientation(reversed(outer)) == -1, "orientation");
    // Both counterclockwise: truetype wants a clockwise outer and a counterclockwise hole.
    const auto tt = with_direction(shape({outer, hole}), Direction::truetype);
    require(tt && orientation(tt->contours[0]) == -1 && orientation(tt->contours[1]) == 1, "truetype direction");
    require(fill_moments(*tt).moments.area == 12, "even-odd hole after correction");
    const auto ps = with_direction(*tt, Direction::postscript);
    require(ps && orientation(ps->contours[0]) == 1 && orientation(ps->contours[1]) == -1, "postscript direction");
    require(with_direction(*ps, Direction::postscript)->contours == ps->contours, "correction is idempotent");
    require(!with_direction(shape({rect(0, 0, 2, 2), rect(1, 1, 3, 3)}), Direction::truetype),
            "crossing contours are not reoriented");
}

void boxes() {
    require(!bounds(Outline{}), "empty outline has no box");
    auto b = bounds(shape({rect(-1, 2, 3, 5)}));
    require(b && b->exact && b->xmin == -1 && b->ymin == 2 && b->xmax == 3 && b->ymax == 5, "rectangle box");
    b = bounds(shape({Contour{{{0, 0}, {4, 0}}, reversed(quad)}}));
    require(b && b->exact && b->ymax == 2 && b->ymin == 0, "quadratic extremum is exact");
    // y = 4t(1-t) in cubic form: rational extremum.
    const Segment arch{{0, 0}, {1, Rational(4, 3)}, {2, Rational(4, 3)}, {3, 0}};
    b = bounds(shape({Contour{arch, {{3, 0}, {0, 0}}}}));
    require(b && b->exact && b->ymax == 1, "cubic with rational extremum");
    // y has derivative 9 - 42t + 42t^2 with discriminant 252, so its extrema are irrational.
    const Rational tol(1, 1000000);
    b = bounds(shape({Contour{cubic, {{4, 2}, {0, 0}}}}), tol);
    require(b && !b->exact, "irrational extrema are enclosed");
    Rational lo = 0, hi = 0;
    for (int k = 0; k <= 4096; ++k) {
        const auto p = evaluate(cubic, Rational(k, 4096));
        lo = std::min(lo, p.y);
        hi = std::max(hi, p.y);
        require(b->xmin <= p.x && p.x <= b->xmax && b->ymin <= p.y && p.y <= b->ymax, "box contains the curve");
    }
    // Sampling every 1/4096 misses the extreme by far less than 1/1000.
    require(hi <= b->ymax && b->ymax - hi < Rational(1, 1000) && b->ymin <= lo && lo - b->ymin < Rational(1, 1000),
            "box is tight");
    require(rejects([] { bounds(shape({rect(0, 0, 1, 1)}), 0); }), "tolerance must be positive");
}

void mass() {
    // Rectangle of width 4 and height 2: I = w^3 h / 12 and w h^3 / 12.
    const auto p = mass_properties(shape({rect(1, 1, 5, 3)}));
    require(p && p->area == 8 && p->centroid == Point{3, 2}, "rectangle centroid");
    require(p->xx == Rational(32, 3) && p->yy == Rational(8, 3) && p->xy == 0, "rectangle central moments");
    require(std::abs(principal_angle(*p)) < 1e-12, "horizontal principal axis");
    // A quarter turn swaps the axes; a shear keeps the area.
    const Affine turn{0, 1, -1, 0, 7, -2};
    const auto q = mass_properties(transformed(shape({rect(1, 1, 5, 3)}), turn));
    require(q && q->area == 8 && q->xx == p->yy && q->yy == p->xx, "rotated moments");
    require(std::abs(std::abs(principal_angle(*q)) - std::numbers::pi / 2) < 1e-12, "vertical principal axis");
    const Affine shear{1, 0, Rational(1, 2), 1, 0, 0};
    require(mass_properties(transformed(shape({rect(1, 1, 5, 3)}), shear))->area == 8, "shear keeps area");
    require(!mass_properties(Outline{}), "empty fill");
}

Rational distance2(const Point &a, const Point &b) {
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
}

void quadratics() {
    const Contour c{cubic, {{4, 2}, {0, 0}}};
    for (const Rational tol : {Rational(1), Rational(1, 10), Rational(1, 1000)}) {
        const auto q = to_quadratics(c, tol);
        require(q && q->back() == c.back(), "line kept");
        const std::size_t n = q->size() - 1;
        for (std::size_t k = 0; k < n; ++k) {
            require((*q)[k].size() == 3, "quadratic pieces");
            for (int j = 0; j <= 32; ++j) {
                const Rational u(j, 32), t = (k + u) / n;
                require(distance2(evaluate((*q)[k], u), evaluate(cubic, t)) <= tol * tol, "approximation error");
            }
        }
        // One piece fewer would break the bound.
        if (n > 1) {
            const Point third{cubic[3].x - 3 * cubic[2].x + 3 * cubic[1].x - cubic[0].x,
                              cubic[3].y - 3 * cubic[2].y + 3 * cubic[1].y - cubic[0].y};
            const Rational m = n - 1;
            require((third.x * third.x + third.y * third.y) / 432 > tol * tol * m * m * m * m * m * m,
                    "smallest piece count");
        }
    }
    require(!to_quadratics(c, Rational(1, 1000000), 8), "piece limit");
    require(to_quadratics(Contour{quad, {{4, 0}, {0, 0}}}, Rational(1, 100))->front() == quad, "quadratic kept");
}

void points() {
    const std::vector<OutlinePoint> list{
        {{0, 0}, true}, {{1, 1}, false}, {{3, 1}, false}, {{4, 0}, true}, {{2, -2}, false}};
    const auto c = from_truetype_points(list);
    require(c.size() == 3 && c[0].back() == Point{2, 1} && c[2].back() == Point{0, 0}, "implied midpoint");
    require(truetype_points(c) == list, "implied point stays implied");
    require(from_truetype_points(truetype_points(c)) == c, "point round trip");
    require(rejects([] { truetype_points(Contour{cubic, {{4, 2}, {0, 0}}}); }), "cubic has no truetype points");
}

void lengths() {
    const auto line = arc_length(Segment{{0, 0}, {3, 4}});
    require(line.lower == 5 && line.upper == 5, "line length");
    // y = x^2 on [0,1]: (2 sqrt 5 + asinh 2) / 4.
    const Rational tol(1, 100000);
    const auto p = arc_length(Segment{{0, 0}, {Rational(1, 2), 0}, {1, 1}}, tol);
    const double exact = (2 * std::sqrt(5.0) + std::asinh(2.0)) / 4;
    require(p.lower.convert_to<double>() <= exact + 1e-12 && exact - 1e-12 <= p.upper.convert_to<double>(),
            "parabola length enclosed");
    require(p.upper - p.lower <= tol, "length tolerance");
    const auto box = arc_length(shape({rect(0, 0, 2, 3)}));
    require(box.lower == 10 && box.upper == 10, "perimeter");
}

void nodes() {
    require(extrema(quad).parameters == std::vector<Rational>{Rational(1, 2)}, "quadratic extreme");
    require(extrema(Segment{{0, 0}, {3, 4}}).parameters.empty(), "line has no extreme");
    require(extrema(cubic).irrational > 0, "irrational cubic extreme");
    const auto j = joins(shape({rect(0, 0, 1, 1)}).contours[0]);
    require(std::all_of(j.begin(), j.end(), [](Join k) { return k == Join::corner; }), "rectangle corners");
    const Contour round = from_truetype_points({{{0, 0}, true}, {{1, 1}, false}, {{3, 1}, false}, {{4, 0}, true},
                                                {{2, -2}, false}});
    require(joins(round)[0] == Join::smooth && joins(round)[1] == Join::corner, "implied point is smooth");
    const Contour spike{{{0, 0}, {2, 0}}, {{2, 0}, {1, 0}}, {{1, 0}, {1, 1}, {0, 0}}};
    require(joins(spike)[0] == Join::cusp, "cusp");
    const auto square = shape({rect(0, 0, 2, 2)});
    require(contains(square, {1, 1}) == true && contains(square, {3, 1}) == false &&
                !contains(square, {2, 1}),
            "point inside");
}

void glyph(const char *path) {
    const Font font{std::filesystem::path(path)};
    const auto o = font.outline(152);
    require(with_direction(o, Direction::truetype)->contours == o.contours, "stored truetype directions");
    const auto ps = with_direction(o, Direction::postscript);
    require(ps && ps->contours.size() == 4, "postscript copy");
    for (std::size_t i = 0; i < 4; ++i)
        require(orientation(ps->contours[i]) == -orientation(o.contours[i]), "every contour reversed");
    const auto b = bounds(o);
    require(b && b->exact, "quadratic glyph box is exact");
    require(b->xmin >= 115 && b->ymin >= -29 && b->xmax <= 1497 && b->ymax <= 1870, "box inside control box");
    const auto m = mass_properties(o);
    require(m && m->area == Rational(10417531, 12), "glyph area");
    for (const auto &c : o.contours)
        require(from_truetype_points(truetype_points(c)) == c, "glyph point round trip");
    // Slanting by 1/5 moves the extremes off the nodes; splitting restores them.
    const Affine slant{1, 0, Rational(1, 5), 1, 0, 0};
    const auto italic = transformed(o, slant);
    std::size_t added = 0;
    for (const auto &c : italic.contours) {
        const auto e = with_extrema(c);
        require(e.unresolved == 0, "quadratic extremes are rational");
        added += e.added;
        for (const auto &s : e.contour)
            require(extrema(s).parameters.empty(), "every extreme on a node");
    }
    require(added > 0, "slant needs new extreme points");
    const auto len = arc_length(o);
    require(len.upper - len.lower <= Rational(1, 1024) && len.lower > 0, "glyph perimeter");
    require(b->xmin < m->centroid.x && m->centroid.x < b->xmax && b->ymin < m->centroid.y && m->centroid.y < b->ymax,
            "centroid inside the box");
}
} // namespace

int main(int argc, char **argv) {
    try {
        curves();
        directions();
        boxes();
        mass();
        quadratics();
        points();
        lengths();
        nodes();
        if (argc > 1)
            glyph(argv[1]);
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
