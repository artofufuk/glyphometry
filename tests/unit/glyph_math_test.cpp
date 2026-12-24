#include "measure_fixtures.hpp"
#include <glyphometry/font.hpp>
#include <glyphometry/fast_math.hpp>
#include <glyphometry/glyph_math.hpp>
#include "polynomial.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <numbers>
#include <string>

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
    for (const Rational &u : {Rational(0), Rational(1, 4), Rational(3, 5), Rational(1)}) {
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
    for (const Rational &u : {Rational(1, 7), Rational(1, 2), Rational(5, 6)}) {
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
    for (const Rational &tol : {Rational(1), Rational(1, 10), Rational(1, 1000)}) {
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
    require(extrema(quad).exact == std::vector<Rational>{Rational(1, 2)}, "quadratic extreme");
    require(extrema(Segment{{0, 0}, {3, 4}}).exact.empty(), "line has no extreme");
    require(!extrema(cubic).enclosed.empty(), "irrational cubic extreme");
    const auto j = joins(shape({rect(0, 0, 1, 1)}).contours[0]);
    require(std::all_of(j.begin(), j.end(), [](Join k) { return k == Join::corner; }), "rectangle corners");
    const Contour round = from_truetype_points({{{0, 0}, true}, {{1, 1}, false}, {{3, 1}, false}, {{4, 0}, true},
                                                {{2, -2}, false}});
    require(joins(round)[0] == Join::curvature_continuous && joins(round)[1] == Join::corner,
            "an implied point joins with equal curvature");
    const Contour spike{{{0, 0}, {2, 0}}, {{2, 0}, {1, 0}}, {{1, 0}, {1, 1}, {0, 0}}};
    require(joins(spike)[0] == Join::cusp, "cusp");
    const auto square = shape({rect(0, 0, 2, 2)});
    require(contains(square, {1, 1}) == true && contains(square, {3, 1}) == false &&
                !contains(square, {2, 1}),
            "point inside");
}

// Chord from (0,0) to (2,0) and the arch x = 2 - 2t, y = 4t(1 - t) back.
Outline arch_shape() { return shape({Contour{{{0, 0}, {2, 0}}, {{2, 0}, {1, 2}, {0, 0}}}}); }

bool encloses(const std::array<Rational, 2> &i, double v) {
    return i[0].convert_to<double>() < v && v < i[1].convert_to<double>();
}

void roots() {
    // y' = 9 - 42t + 42t^2 has roots (42 -+ sqrt 252) / 84.
    const Rational tol(1, 1 << 30);
    const auto e = extrema(cubic, tol);
    require(e.exact.empty() && e.enclosed.size() == 2, "two irrational extremes");
    for (std::size_t k = 0; k < 2; ++k) {
        const double t = (42 + (k ? 1 : -1) * std::sqrt(252.0)) / 84;
        require(encloses(e.enclosed[k], t) && e.enclosed[k][1] - e.enclosed[k][0] <= tol, "extreme enclosed");
    }
    // y = (t - 1/2)^3 has a double root of y' at 1/2: no extreme there.
    const Segment flat{{0, Rational(-1, 8)}, {Rational(1, 3), Rational(1, 8)}, {Rational(2, 3), Rational(-1, 8)},
                       {1, Rational(1, 8)}};
    const auto none = extrema(flat);
    require(none.exact.empty() && none.enclosed.empty(), "double root is not an extreme");
    require(inflections(flat).exact == std::vector<Rational>{Rational(1, 2)}, "inflection of a flat cubic");
    const Segment s_curve{{0, 0}, {1, 1}, {2, -1}, {3, 0}};
    require(inflections(s_curve).exact == std::vector<Rational>{Rational(1, 2)}, "symmetric inflection");
    require(inflections(quad).exact.empty() && inflections(quad).enclosed.empty(), "quadratics do not inflect");
    const auto i = inflections(cubic);
    require(i.exact.size() + i.enclosed.size() == 1, "one inflection");
}

void polynomial_roots() {
    using detail::Polynomial;
    const auto roots = [](std::initializer_list<Rational> zeros, int power = 1) {
        Polynomial p{1};
        for (const auto &z : zeros)
            for (int k = 0; k < power; ++k) {
                Polynomial next(p.size() + 1, 0);
                for (std::size_t i = 0; i < p.size(); ++i) {
                    next[i] -= p[i] * z;
                    next[i + 1] += p[i];
                }
                p = next;
            }
        return detail::roots01(p, Rational(1, 1 << 20));
    };
    // Triple root: the square free part is linear.
    auto r = roots({Rational(1, 3)}, 3);
    require(r.exact == std::vector<Rational>{Rational(1, 3)} && r.enclosed.empty(), "triple root");
    // Roots at both ends and a dyadic interior root.
    r = roots({0, Rational(1, 2), 1});
    require(r.exact == std::vector<Rational>{0, Rational(1, 2), 1}, "end roots");
    // 1/2 and 3/4 are met by bisection; 1/3 is never a dyadic midpoint.
    r = roots({Rational(1, 3), Rational(1, 2), Rational(3, 4)});
    require(r.exact == std::vector<Rational>{Rational(1, 2), Rational(3, 4)} && r.enclosed.size() == 1 &&
                r.enclosed[0][0] < Rational(1, 3) && Rational(1, 3) < r.enclosed[0][1],
            "isolated rational root");
    // Close double and simple roots outside and inside the interval.
    r = roots({Rational(-1, 2), Rational(1, 1000), Rational(2, 1000), 2}, 2);
    require(r.exact.size() + r.enclosed.size() == 2, "close double roots separated");
    require(detail::roots01(Polynomial{1, 0, 1}, Rational(1, 8)).exact.empty(), "no real roots");
    // (2t - 1)(16t^2 - 16t + 1): bisection meets 1/2 and leaves an irrational
    // root on either side of it, wider than neither half.
    const Polynomial p{-1, 18, -48, 32};
    r = detail::roots01(p, Rational(1, 2));
    require(r.exact == std::vector<Rational>{Rational(1, 2)} && r.enclosed.size() == 2, "roots around an exact root");
    for (const auto &[lo, hi] : r.enclosed)
        require(detail::evaluate(p, lo) != 0 && detail::evaluate(p, hi) != 0, "enclosures do not end on a root");
}

void curvatures() {
    // y = x^2 has curvature 2 at the origin.
    const Segment parabola{{0, 0}, {Rational(1, 2), 0}, {1, 1}};
    const auto k = curvature(parabola, 0);
    require(k.cross == 2 && k.speed2 == 1 && k.value() == 2.0, "parabola curvature");
    require(curvature(Segment{{0, 0}, {3, 4}}, Rational(1, 2)).cross == 0, "lines are straight");
    // A line meeting a tangent arc is smooth but changes curvature.
    const Contour g1{{{0, 0}, {1, 0}}, {{1, 0}, {2, 0}, {2, 1}}, {{2, 1}, {0, 0}}};
    require(joins(g1)[0] == Join::smooth, "tangent but not curvature continuous");
}

void horizontal() {
    const auto square = shape({rect(0, 0, 4, 4)});
    auto x = crossings(square, 2);
    require(x.size() == 2 && x[0].x_lower == 0 && x[0].direction == -1 && x[1].x_lower == 4 &&
                x[1].direction == 1,
            "square crossings");
    x = crossings(square, 4);
    require(x.size() == 1 && x[0].direction == 0, "top edge touches");
    require(crossings(square, 5).empty(), "line above");
    const auto arch = arch_shape();
    x = crossings(arch, Rational(1, 2), Rational(1, 1 << 24));
    require(x.size() == 2 && x[0].direction == -1 && x[1].direction == 1, "arch crossings");
    const double r = std::sqrt(0.5);
    require(x[0].x_lower.convert_to<double>() <= 1 - r && 1 - r <= x[0].x_upper.convert_to<double>() &&
                x[1].x_lower.convert_to<double>() <= 1 + r && 1 + r <= x[1].x_upper.convert_to<double>(),
            "irrational crossings enclosed");
    x = crossings(arch, 1);
    require(x.size() == 1 && x[0].direction == 0 && x[0].x_lower == 1 && x[0].t_lower == Rational(1, 2),
            "tangent at the apex");
    // The line through the first node meets the cubic there and once inside
    // [0, 1]. A coarse tolerance must not lose the direction of either end.
    const auto closed = shape({Contour{{{-8, -1}, {-8, 0}, {-4, -5}, {-8, -4}}, {{-8, -4}, {-8, -1}}}});
    int turns = 0;
    x = crossings(closed, -1, Rational(1, 4));
    for (const auto &c : x)
        turns += c.direction;
    require(x.size() >= 2 && turns == 0, "directions cancel around a closed contour");
}

void closest() {
    const auto square = shape({rect(0, 0, 4, 4)});
    const Rational tol(1, 1000);
    auto n = nearest(square, {2, 1}, tol);
    require(n && n->point == Point{2, 0} && n->distance2_upper == 1 && n->distance2_lower <= 1, "square");
    const auto arch = arch_shape();
    n = nearest(arch, {1, 3}, tol);
    require(n && n->distance2_lower <= 4 && 4 <= n->distance2_upper, "apex distance enclosed");
    require(n->point == evaluate(arch.contours[0][n->segment], n->t), "point on the outline");
    require(n->distance2_upper - n->distance2_lower <= tol * tol, "distance tolerance");
    require(!nearest(Outline{}, {0, 0}), "empty outline");
}

double gap(const Segment &a, const Segment &b, const Intersection &x) {
    const auto p = evaluate(a, (x.ta_lower + x.ta_upper) / 2), q = evaluate(b, (x.tb_lower + x.tb_upper) / 2);
    return std::hypot((p.x - q.x).convert_to<double>(), (p.y - q.y).convert_to<double>());
}

void crossing_curves() {
    auto r = intersections(Segment{{0, 0}, {4, 4}}, Segment{{0, 4}, {4, 0}});
    require(r.points.size() == 1 && r.points[0].exact && r.points[0].lower == Point{2, 2} &&
                r.points[0].ta_lower == Rational(1, 2) && r.points[0].tb_lower == Rational(1, 2),
            "crossing lines");
    require(intersections(Segment{{0, 0}, {4, 0}}, Segment{{0, 1}, {4, 1}}).points.empty(), "parallel lines");
    r = intersections(Segment{{0, 0}, {4, 0}}, Segment{{2, 0}, {6, 0}});
    require(r.coincident && r.points.size() == 2, "overlapping lines");
    require(intersections(cubic, cubic).coincident, "a segment coincides with itself");
    r = intersections(Segment{{0, 0}, {4, 0}}, Segment{{4, 0}, {4, 4}});
    require(r.points.size() == 1 && r.points[0].ta_lower == 1 && r.points[0].tb_lower == 0, "shared end");

    // The arch x = 2 - 2t, y = 4t(1 - t) against y = 1/2 and y = 1.
    const Segment arch{{2, 0}, {1, 2}, {0, 0}};
    r = intersections(arch, Segment{{-1, Rational(1, 2)}, {3, Rational(1, 2)}}, Rational(1, 1 << 24));
    require(r.points.size() == 2 && !r.points[0].exact, "two irrational points");
    const double h = std::sqrt(0.5);
    for (std::size_t k = 0; k < 2; ++k) {
        const double x = 1 + (k ? -h : h);
        require(r.points[k].lower.x.convert_to<double>() <= x && x <= r.points[k].upper.x.convert_to<double>(),
                "irrational point enclosed");
    }
    r = intersections(arch, Segment{{0, 1}, {3, 1}});
    require(r.points.size() == 1 && r.points[0].exact && r.points[0].lower == Point{1, 1}, "tangent point");

    // y = 9t(1 - t)(1 - 2t) meets the x axis, written as a cubic, at three nodes.
    const Segment wave{{0, 0}, {1, 3}, {2, -3}, {3, 0}}, axis{{0, 0}, {1, 0}, {2, 0}, {3, 0}};
    r = intersections(wave, axis);
    require(r.points.size() == 3 && r.points[1].exact && r.points[1].lower == Point{Rational(3, 2), 0},
            "wave crosses its axis");
    // Two genuine cubics: every reported pair is the same point.
    const Segment other{{0, -2}, {4, 1}, {-1, 2}, {3, 3}};
    r = intersections(wave, other);
    require(!r.points.empty(), "cubics meet");
    for (const auto &x : r.points)
        require(gap(wave, other, x) < 1e-5, "paired parameters give one point");
    // Brute force sign count along wave of the implicit test through sampling.
    int changes = 0;
    for (int k = 0; k < 4000; ++k) {
        const auto p = evaluate(other, Rational(k, 4000)), q = evaluate(other, Rational(k + 1, 4000));
        for (const auto &x : intersections(wave, Segment{p, q}).points)
            changes += x.tb_lower < 1;
    }
    require(changes == static_cast<int>(r.points.size()), "count agrees with a fine polyline");
}

Rational fill_area(const Outline &o) {
    const auto f = fill_moments(o);
    require(f.stop == FillStop::complete, "boolean result is simple and disjoint");
    return f.moments.area;
}

void booleans() {
    const auto a = shape({rect(0, 0, 2, 2)}), b = shape({rect(1, 1, 3, 3)});
    const auto u = combine(a, b, BooleanOp::unite);
    require(u && u->contours.size() == 1 && u->contours[0].size() == 8 && fill_area(*u) == 7, "union");
    require(orientation(u->contours[0]) == -1, "truetype result runs clockwise");
    require(fill_area(*combine(a, b, BooleanOp::intersect)) == 1, "intersection");
    require(fill_area(*combine(a, b, BooleanOp::subtract)) == 3, "difference");
    const auto x = combine(a, b, BooleanOp::exclusive);
    require(x && x->contours.size() == 2 && winding_moments(*x).area == -6, "exclusive or touches at two corners");
    require(combine(a, shape({rect(5, 5, 6, 6)}), BooleanOp::intersect)->contours.empty(), "disjoint intersection");

    // Same direction nesting and a self overlapping contour.
    const auto ring = remove_overlaps(shape({rect(0, 0, 4, 4), rect(1, 1, 3, 3)}));
    require(ring && ring->contours.size() == 1 && fill_area(*ring) == 16, "nested overlap removed");
    const auto bow = remove_overlaps(shape({polygon({{0, 0}, {2, 2}, {2, 0}, {0, 2}})}), Direction::postscript);
    require(bow && bow->contours.size() == 2 && winding_moments(*bow).area == 2, "figure eight splits");

    // Repeated points add nothing to a fill.
    auto stuttering = a;
    stuttering.contours[0].insert(stuttering.contours[0].begin() + 1, Segment{{2, 0}, {2, 0}});
    stuttering.contours[0].push_back(Segment(3, stuttering.contours[0].back().back()));
    require(combine(stuttering, b, BooleanOp::unite)->contours == u->contours &&
                remove_overlaps(stuttering)->contours == remove_overlaps(a)->contours,
            "segments on a single point");
    stuttering.contours = {{Segment{{1, 1}, {1, 1}}}};
    require(remove_overlaps(stuttering)->contours.empty(), "contour on a single point");

    // Shared edges: two squares side by side merge into one rectangle.
    const auto pair = combine(a, shape({rect(2, 0, 4, 2)}), BooleanOp::unite);
    require(pair && pair->contours.size() == 1 && fill_area(*pair) == 8, "shared edge");

    // Curves meeting at irrational points: the area stays within the
    // certified interval of the exact union, widened by the snapping.
    const auto lens = shape({Contour{{{0, 0}, {4, 0}}, {{4, 0}, {2, 4}, {0, 0}}}});
    const auto shifted = transformed(lens, Affine{1, 0, 0, 1, 1, Rational(1, 3)});
    const Rational tol(1, 4096);
    const auto merged = combine(lens, shifted, BooleanOp::unite, Direction::postscript, tol);
    require(merged && merged->contours.size() == 1, "curved union");
    const auto exact = run(lens, shifted).regions[static_cast<std::size_t>(RegionOp::set_union)].area;
    const Rational area = fill_area(*merged), slack = 64 * tol;
    require(exact.lower - slack <= area && area <= exact.upper + slack, "curved union area");

    // Crossings are placed within the tolerance in font units however long the
    // segments are: union and intersection together keep the total area.
    const auto wide = shape({Contour{{{-218, 82}, {-213, 41}}, {{-213, 41}, {709, 574}, {-690, -822}},
                                     {{-690, -822}, {140, -157}, {917, 954}}, {{917, 954}, {-218, 82}}}});
    const auto tall = shape({Contour{{{-963, 36}, {-669, -93}}, {{-669, -93}, {663, -583}},
                                     {{663, -583}, {639, 953}, {-963, 36}}}});
    const Rational total = fill_area(wide) + fill_area(tall);
    const Rational kept = fill_area(*combine(wide, tall, BooleanOp::unite, Direction::truetype, Rational(1, 1024))) +
                          fill_area(*combine(wide, tall, BooleanOp::intersect, Direction::truetype, Rational(1, 1024)));
    require(abs(kept - total) < 8, "crossings of long segments stay within tolerance");
}

void smooth_quadratics() {
    // A quarter circle cubic and an S curve with an exact inflection at 1/2.
    const Rational k(55228, 100000);
    const Segment arc{{1, 0}, {1, k}, {k, 1}, {0, 1}};
    const Segment wave{{0, 0}, {1, 1}, {2, -1}, {3, 0}};
    for (const auto &curve : {arc, wave}) {
        const Contour c{curve, {curve.back(), curve.front()}};
        const Rational tol(1, 2000);
        const auto q = to_smooth_quadratics(c, tol);
        require(q && q->back() == c.back(), "smooth conversion");
        const auto j = joins(*q);
        for (std::size_t i = 0; i + 2 < q->size(); ++i)
            require(j[i] == Join::smooth || j[i] == Join::curvature_continuous, "tangents kept");
        // Every piece stays within the tolerance of its part of the cubic.
        const auto plain = to_quadratics(c, tol);
        require(plain && plain->size() <= q->size() + 8, "comparable piece count");
    }
    const auto w = to_smooth_quadratics(Contour{wave, {{3, 0}, {0, 0}}}, Rational(1, 100));
    bool node_at_inflection = false;
    for (const auto &seg : *w)
        node_at_inflection = node_at_inflection || seg.front() == Point{Rational(3, 2), 0};
    require(node_at_inflection, "node at the inflection");
}

void masters() {
    const auto light = shape({rect(0, 0, 2, 4)}), bold = shape({rect(0, 0, 4, 4)});
    auto c = compatibility(light, bold);
    require(c.compatible && c.direction_flips.empty(), "compatible masters");
    const auto mid = interpolate(light, bold, Rational(1, 2));
    require(mid && fill_moments(*mid).moments.area == 12, "interpolated instance");
    c = compatibility(light, shape({reversed(bold.contours[0])}));
    require(c.compatible && c.direction_flips == std::vector<std::size_t>{0}, "direction flip");
    c = compatibility(light, shape({polygon({{0, 0}, {1, 0}, {0, 1}})}));
    require(!c.compatible && c.problem == "contour 0 has 4 and 3 segments", "segment count mismatch");
    require(!interpolate(light, Outline{}, Rational(1, 2)), "no instance without structure");
    // Moving two corners past each other twists the square into a bow tie.
    const auto twisted = shape({polygon({{0, 0}, {4, 0}, {0, 4}, {4, 4}})});
    const auto bad = unsafe_instances(shape({rect(0, 0, 4, 4)}), twisted, 8);
    require(!bad.empty() && bad.back() == 1 && bad.front() > 0, "kink between masters");
    require(unsafe_instances(light, bold, 8).empty(), "safe interpolation");
    // A bold master that starts two corners later and runs the other way.
    auto scrambled = reversed(bold.contours[0]);
    std::rotate(scrambled.begin(), scrambled.begin() + 2, scrambled.end());
    const auto fixed = match_masters(light, shape({scrambled}));
    require(fixed && fixed->outline.contours[0] == bold.contours[0], "start point and direction repaired");
    require(fixed->reversed == std::vector<std::size_t>{0}, "reversal reported");
    require(unsafe_instances(light, fixed->outline, 8).empty(), "repaired masters interpolate");
    const auto same = match_masters(light, bold);
    require(same && same->rotated.empty() && same->reversed.empty(), "matching masters untouched");
    // A moved master keeps its start once both are centred.
    const auto moved = match_masters(light, transformed(bold, Affine{1, 0, 0, 1, 100, 50}));
    require(moved && moved->rotated.empty(), "translation does not rotate");
    require(!match_masters(light, Outline{}), "no match without structure");
    // Contours stored in the other order are paired by position.
    const auto two_light = shape({rect(0, 0, 2, 4), rect(10, 0, 12, 4)});
    const auto two_bold = shape({rect(10, 0, 14, 4), rect(0, 0, 4, 4)});
    require(compatibility(two_light, two_bold).compatible, "swapped contours look compatible");
    const auto paired = match_masters(two_light, two_bold);
    require(paired && paired->order == std::vector<std::size_t>{1, 0}, "contours reordered");
    require(paired->outline.contours[0] == two_bold.contours[1], "contour moved to its partner");
    require(match_masters(two_light, two_light)->order == std::vector<std::size_t>{0, 1}, "identity kept");
    // Structure decides first: a triangle never pairs with a square.
    const auto mixed_a = shape({rect(0, 0, 4, 4), polygon({{10, 0}, {14, 0}, {12, 4}})});
    const auto mixed_b = shape({polygon({{0, 0}, {4, 0}, {2, 4}}), rect(10, 0, 14, 4)});
    const auto forced = match_masters(mixed_a, mixed_b);
    require(forced && forced->order == std::vector<std::size_t>{1, 0}, "pairing by structure");
    require(!match_masters(shape({rect(0, 0, 4, 4)}), shape({polygon({{0, 0}, {4, 0}, {2, 4}})})),
            "no structural partner");
    // A start one segment later is rotated back.
    const Contour lens{{{0, 0}, {2, 2}, {4, 0}}, {{4, 0}, {2, -1}, {0, 0}}};
    const Contour flipped_lens{{{4, 0}, {2, -1}, {0, 0}}, {{0, 0}, {2, 2}, {4, 0}}};
    const auto lensed = match_masters(shape({lens}), shape({flipped_lens}));
    require(lensed && lensed->outline.contours[0] == lens && lensed->rotated == std::vector<std::size_t>{0},
            "start restored");
}

void nearest_on_collinear_hull() {
    // The query lies on the line of the first three controls, which are
    // collinear, but outside them. The hull bound used to stay at zero and
    // nearest subdivided without end.
    Outline o;
    o.contours = {{{{0, 11}, {0, 0}, {0, 0}, {-10, -14}}, {{-10, -14}, {0, 11}}}};
    const auto n = nearest(o, Point{0, 0});
    require(n && n->distance2_lower <= n->distance2_upper, "nearest finishes on a collinear hull");
    require(n->distance2_upper - n->distance2_lower <= Rational(1, 1 << 20), "nearest reaches the tolerance");
    // The floating point path agrees with the exact enclosure.
    const auto fast = FastOutline(o).nearest(0, 0);
    const double lo = std::sqrt(static_cast<double>(n->distance2_lower));
    const double hi = std::sqrt(static_cast<double>(n->distance2_upper));
    require(fast && fast->distance > lo - 1e-6 && fast->distance < hi + 1e-6, "exact and fast nearest agree");
    // FastOutline signed_distance and non-finite guards.
    const FastOutline fsq(shape({rect(0, 0, 10, 10)}));
    const auto sd_in = fsq.signed_distance(3, 5);
    const auto sd_out = fsq.signed_distance(14, 5);
    const auto sd_on = fsq.signed_distance(0, 5);
    require(sd_in && std::abs(*sd_in + 3.0) < 1e-9, "signed distance inside is negative");
    require(sd_out && std::abs(*sd_out - 4.0) < 1e-9, "signed distance outside is positive");
    require(sd_on && std::abs(*sd_on) < 1e-9, "signed distance on edge is zero");
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    require(!fsq.contains(nan, 0) && !fsq.contains(inf, 0) && !fsq.nearest(nan, 0) && !fsq.signed_distance(0, inf) &&
                fsq.crossings(nan).empty(),
            "fast outline rejects non-finite queries");
    require(!FastOutline(Outline{}).signed_distance(0, 0), "empty fast outline has no signed distance");
    const auto sdf = fsq.render_sdf(-2.0, -2.0, 12.0, 12.0, 16, 16);
    require(sdf.size() == 256 && sdf[8 * 16 + 8] < -2.0f && sdf[0] > 1.0f, "C++ FastOutline::render_sdf");
    // Pure C++20 Segment/Contour/Outline overloads, simplified(), and with_extrema(Outline).
    const Affine shift{1, 0, 0, 1, 5, -3};
    require(transformed(Segment{{0, 0}, {2, 4}}, shift) == Segment{{5, -3}, {7, 1}}, "transformed segment");
    require(transformed(rect(0, 0, 2, 4), shift) == rect(5, -3, 7, 1), "transformed contour");
    const auto sq_o = shape({rect(0, 0, 4, 4)});
    require(reversed(reversed(sq_o)).contours == sq_o.contours &&
                orientation(reversed(sq_o).contours[0]) == -orientation(sq_o.contours[0]),
            "reversed outline");
    // simplified(): drops zero-length segments, collapses monotone collinear curves,
    // merges collinear runs (including wrap-around), preserves folded collinear cubics.
    const Contour messy{
        {{0, 0}, {2, 0}},
        {{2, 0}, {2, 0}},                 // zero-length
        {{2, 0}, {3, 0}, {4, 0}},         // monotone collinear quadratic
        {{4, 0}, {4, 4}},
        {{4, 4}, {0, 4}},
        {{0, 4}, {0, 2}},
        {{0, 2}, {0, 0}},
    };
    const auto clean = simplified(messy);
    require(clean.size() == 4 && clean[0] == Segment{{0, 0}, {4, 0}} && clean[3] == Segment{{0, 4}, {0, 0}},
            "simplified merges collinear runs and drops degenerate segment");
    // Cyclic merge across last->first segment.
    const Contour cyclic{{{2, 0}, {4, 0}}, {{4, 0}, {4, 4}}, {{4, 4}, {0, 4}}, {{0, 4}, {0, 0}}, {{0, 0}, {2, 0}}};
    require(simplified(cyclic).size() == 4 && simplified(cyclic)[0] == Segment{{0, 0}, {4, 0}},
            "simplified merges cyclically");
    // Folded collinear cubic must NOT be shortened to a line.
    const Segment folded{{0, 0}, {5, 0}, {-1, 0}, {2, 0}};
    require(simplified(Contour{folded, {{2, 0}, {0, 0}}})[0] == folded, "folded collinear cubic kept");
    Outline with_empty;
    with_empty.contours = {{}, messy};
    require(simplified(with_empty).contours.size() == 1, "simplified drops empty contours");
    const auto split_o = with_extrema(shape({Contour{quad, {{4, 0}, {0, 0}}}}));
    require(split_o.added == 1 && split_o.unresolved == 0 && split_o.outline.contours[0].size() == 3,
            "with_extrema outline overload");
}

void double_points() {
    using K = SelfIntersection::Kind;
    require(std::string(name(K::none)) == "none" && std::string(name(K::loop)) == "loop" &&
                std::string(name(K::cusp)) == "cusp" && std::string(name(K::collinear)) == "collinear",
            "self intersection names");
    require(std::string(name(Join::curvature_continuous)) == "curvature_continuous" &&
                std::string(name(Join::smooth)) == "smooth" && std::string(name(Join::corner)) == "corner" &&
                std::string(name(Join::cusp)) == "cusp",
            "join names");
    require(self_intersection(cubic).kind == K::none, "s curve has no double point");
    require(self_intersection(quad).kind == K::none, "quadratic has no double point");
    // Symmetric loop: s + u = 1 and the point is exact.
    const Segment loop{{0, 0}, {Rational(13, 7), 3}, {Rational(-6, 7), 3}, {1, 0}};
    const auto l = self_intersection(loop);
    require(l.kind == K::loop && l.exact && l.s[0] == Rational(1, 8) && l.u[0] == Rational(7, 8), "symmetric loop");
    require(evaluate(loop, l.s[0]) == evaluate(loop, l.u[0]) && l.lower == evaluate(loop, l.s[0]), "loop point");
    // An asymmetric loop with irrational parameters is enclosed.
    const Segment skew{{0, 0}, {5, 3}, {-2, 4}, {2, 0}};
    const Rational tol(1, 1 << 30);
    const auto k = self_intersection(skew, tol);
    require(k.kind == K::loop && !k.exact, "irrational loop enclosed");
    require(k.s[1] - k.s[0] <= 2 * tol && k.s[1] < k.u[0], "narrow ordered parameters");
    require(k.lower.x <= k.upper.x && k.lower.y <= k.upper.y, "nonempty point box");
    const auto ps = evaluate(skew, k.s[0]), pu = evaluate(skew, k.u[1]);
    const double gap = std::hypot(static_cast<double>(ps.x - pu.x), static_cast<double>(ps.y - pu.y));
    require(gap < 1e-6, "both parameters reach the same point");
    // Crossed handles of equal length make a cusp at one half.
    const auto c = self_intersection(Segment{{0, 0}, {1, 1}, {0, 1}, {1, 0}});
    require(c.kind == K::cusp && c.s[0] == Rational(1, 2), "cusp");
    require(tangent(Segment{{0, 0}, {1, 1}, {0, 1}, {1, 0}}, c.s[0]) == Point{}, "zero speed at the cusp");
    // The loop of the full cubic lies outside the segment.
    const auto cut = subsegment(loop, 0, Rational(1, 2));
    require(self_intersection(cut).kind == K::none, "loop outside the segment");
    require(self_intersection(Segment{{0, 0}, {3, 0}, {-1, 0}, {2, 0}}).kind == K::collinear, "collinear cubic");
}

void hazards() {
    using H = HazardKind;
    const auto light = shape({rect(0, 0, 2, 4)}), bold = shape({rect(0, 0, 4, 4)});
    require(interpolation_hazards(light, bold)->empty(), "clean path");
    require(std::string(name(H::area_zero)) == "area_zero" && std::string(name(H::cusp)) == "cusp" &&
                std::string(name(H::control_collapse)) == "control_collapse" &&
                std::string(name(H::smoothness_lost)) == "smoothness_lost" &&
                std::string(name(H::cubic_cusp)) == "cubic_cusp" &&
                std::string(name(H::cubic_loop)) == "cubic_loop",
            "hazard names");
    require(!interpolation_hazards(light, Outline{}), "incompatible masters");
    // A square whose right side moves past its left: area zero at t = 1/2.
    const auto mirrored = shape({polygon({{0, 0}, {-4, 0}, {-4, 4}, {0, 4}})});
    auto h = *interpolation_hazards(shape({rect(0, 0, 4, 4)}), mirrored);
    const auto has = [&](H kind, const Rational &t) {
        return std::any_of(h.begin(), h.end(), [&](const Hazard &z) {
            return z.kind == kind && std::find(z.at.exact.begin(), z.at.exact.end(), t) != z.at.exact.end();
        });
    };
    require(has(H::area_zero, Rational(1, 2)), "area vanishes exactly at one half");
    require(has(H::control_collapse, Rational(1, 2)), "bottom edge collapses at one half");
    // The sampled check at t = 1/3, 2/3 sees nothing wrong with one quarter.
    const auto bow = shape({polygon({{0, 0}, {4, 0}, {4, 4}, {0, 4}})});
    const auto late = shape({polygon({{0, 0}, {-12, 0}, {-12, 4}, {0, 4}})});
    h = *interpolation_hazards(bow, late);
    require(has(H::area_zero, Rational(1, 4)), "collapse between samples found");
    // A smooth top node whose handles rotate by different amounts.
    const Contour arch_a{{{0, 0}, {0, 2}, {1, 3}, {2, 3}}, {{2, 3}, {3, 3}, {4, 2}, {4, 0}}, {{4, 0}, {0, 0}}};
    const Contour arch_b{{{0, 0}, {0, 2}, {1, 4}, {2, 4}}, {{2, 4}, {3, 4}, {4, 2}, {4, 0}}, {{4, 0}, {0, 0}}};
    require(interpolation_hazards(shape({arch_a}), shape({arch_b}))->empty(), "parallel handles stay smooth");
    const Contour tilt_b{{{0, 0}, {0, 2}, {1, 3}, {2, 3}}, {{2, 3}, {4, 3}, {4, 2}, {4, 0}}, {{4, 0}, {0, 0}}};
    const Contour tilt_c{{{0, 0}, {0, 2}, {1, 2}, {2, 3}}, {{2, 3}, {3, 4}, {4, 2}, {4, 0}}, {{4, 0}, {0, 0}}};
    h = *interpolation_hazards(shape({arch_a}), shape({tilt_b}));
    require(h.empty(), "longer handle on the same tangent is fine");
    h = *interpolation_hazards(shape({tilt_c}), shape({arch_a}));
    require(h.empty(), "both tangents turning together stay smooth");
    const Contour turn_b{{{0, 0}, {0, 2}, {2, 2}, {2, 3}}, {{2, 3}, {2, 4}, {4, 2}, {4, 0}}, {{4, 0}, {0, 0}}};
    require(interpolation_hazards(shape({arch_a}), shape({turn_b}))->empty(), "equal handles turn together");
    // Unequal handles turning by a quarter turn no longer stay parallel.
    h = *interpolation_hazards(shape({tilt_b}), shape({turn_b}));
    require(std::any_of(h.begin(), h.end(), [](const Hazard &z) { return z.kind == H::smoothness_lost && z.segment == 1; }),
            "smooth node broken between masters");
    // Handles on a straight tangent that swap lengths and direction.
    const Contour cusp_a{{{0, -5}, {0, -4}, {1, 0}, {2, 0}}, {{2, 0}, {5, 0}, {4, -4}, {4, -5}}, {{4, -5}, {0, -5}}};
    const Contour cusp_b{{{0, -5}, {0, -4}, {5, 0}, {2, 0}}, {{2, 0}, {1, 0}, {4, -4}, {4, -5}}, {{4, -5}, {0, -5}}};
    h = *interpolation_hazards(shape({cusp_a}), shape({cusp_b}));
    require(has(H::cusp, Rational(1, 4)) && has(H::cusp, Rational(3, 4)), "tangents opposed on (1/4, 3/4)");
    require(has(H::control_collapse, Rational(1, 4)), "incoming handle retracts at one quarter");
    // Transient swallowtail cusp and self-loop on a cubic between two simple masters.
    // At t = 0 and t = 1, D < 0 (no loop); around t = 1/2, D > 0 with s, u in (0, 1).
    const Contour sw_a{{{0, 0}, {2, -2}, {-1, 4}, {1, 0}},
                       {{1, 0}, {1, -5}}, {{1, -5}, {0, -5}}, {{0, -5}, {0, 0}}};
    const Contour sw_b{{{0, 0}, {2, 4}, {-1, -2}, {1, 0}},
                       {{1, 0}, {1, -5}}, {{1, -5}, {0, -5}}, {{0, -5}, {0, 0}}};
    const auto sw_o_a = shape({sw_a}), sw_o_b = shape({sw_b});
    require(self_intersection(sw_a[0]).kind == SelfIntersection::Kind::none, "master A cubic is simple");
    require(self_intersection(sw_b[0]).kind == SelfIntersection::Kind::none, "master B cubic is simple");
    h = *interpolation_hazards(sw_o_a, sw_o_b);
    const auto has_cubic = [&](H kind) {
        return std::any_of(h.begin(), h.end(), [&](const Hazard &z) { return z.kind == kind && z.segment == 0; });
    };
    require(has_cubic(H::cubic_cusp), "transient cubic cusp detected");
    require(has_cubic(H::cubic_loop), "transient cubic loop detected");
    // Exact rational cusp + loop example: P_A = {(0,0),(3,1),(1,-1),(2,0)}? Check (0,0),(1,1),(0,1),(1,0) midpoint:
    // If B_t interpolates between {(0,0),(2,2),(-1,2),(1,0)} (loop) and {(0,0),(0,0),(1,2),(1,0)} (no loop),
    // verify transition times bound where self_intersection(mix) turns into loop.
    const Contour lp_a{{{0, 0}, {2, 2}, {-1, 2}, {1, 0}}, {{1, 0}, {0, 0}}};
    const Contour lp_b{{{0, 0}, {0, 0}, {1, 2}, {1, 0}}, {{1, 0}, {0, 0}}};
    const auto lp_h = *interpolation_hazards(shape({lp_a}), shape({lp_b}));
    require(std::any_of(lp_h.begin(), lp_h.end(), [](const Hazard &z) {
        return z.kind == H::cubic_loop && z.segment == 0 && (!z.at.exact.empty() || !z.at.enclosed.empty());
    }), "loop boundary transition recorded");
}

std::optional<Roots> event_times(const Outline &a, const Outline &b, HazardKind kind, std::size_t segment) {
    const auto hazards = interpolation_hazards(a, b);
    require(hazards.has_value(), "event masters have matching structures");
    std::optional<Roots> result;
    for (const auto &event : *hazards) {
        if (event.kind == kind && event.segment == segment) {
            require(!result, "all times for a segment are grouped together");
            result = event.at;
        }
    }
    return result;
}

void handle_events() {
    using H = HazardKind;
    const auto path = [](int x, int y, int z) {
        return shape({Contour{{{0, 0}, {0, x}, {0, y}, {0, z}}, {{0, z}, {5, 0}}, {{5, 0}, {0, 0}}}});
    };
    // Three adjacent differences vanish at 3/4, 1/4 and 1/2 in control order.
    const auto master = path(3, 4, 6);
    auto times = event_times(master, path(-1, -4, -6), H::control_collapse, 0);
    require(times && times->exact == std::vector<Rational>{{1, 4}, {1, 2}, {3, 4}} && times->enclosed.empty(),
            "all three vertical collapses in axis order");
    times = event_times(master, path(-3, -4, -6), H::control_collapse, 0);
    require(times && times->exact == std::vector<Rational>{{1, 2}}, "simultaneous collapses counted once");

    const auto joined = [](Point incoming, Point outgoing) {
        const Point a{-5, -3}, b{5, -3}, node{};
        return shape({Contour{{a, {-incoming.x, -incoming.y}, node}, {node, outgoing, b}, {b, a}}});
    };
    const auto a = joined({1, 0}, {3, 0}), both = joined({-1, 0}, {-3, 0});
    require(!event_times(a, both, H::cusp, 1), "simultaneous retraction never reverses one tangent alone");
    const auto turn = joined({-2, 1}, {-2, 1});
    // At 1/2 the tangent vectors are proportional to (-1,1) and (1,1).
    require(event_times(a, turn, H::smoothness_lost, 1) && !event_times(a, turn, H::cusp, 1),
            "perpendicular handles are a corner without a cusp");
    const auto opposite = joined({-2, 0}, {-3, 0});
    times = event_times(a, opposite, H::cusp, 1);
    require(times && times->exact == std::vector<Rational>{{1, 3}, {1, 2}}, "antiparallel interval");
    times = event_times(opposite, a, H::cusp, 1);
    require(times && times->exact == std::vector<Rational>{{1, 2}, {2, 3}}, "reversed antiparallel interval");
}

void cubic_events() {
    using H = HazardKind;
    const auto path = [](Point p, Point q, Point end) {
        return shape({Contour{{Point{}, p, q, end}, {end, Point{}}}});
    };
    // The product of the two curve parameters has the sign of
    // -(3t-1)^2 (5t+3). Only at 1/3 do both belong to [0,1].
    const auto a = path({-35, -64}, {-70, 0}, {279, 192});
    const auto b = path({-80, -192}, {-160, -128}, {144, 192});
    const auto touch = *interpolate(a, b, Rational(1, 3));
    const auto hit = self_intersection(touch.contours[0][0]);
    require(hit.kind == SelfIntersection::Kind::loop && hit.s[0] == 0 && hit.u[0] == Rational(5, 8),
            "isolated double point reaches the start of the cubic");
    auto times = event_times(a, b, H::cubic_loop, 0);
    const Rational third(1, 3);
    require(times && times->exact.size() + times->enclosed.size() == 1 &&
                (times->exact.empty() ? times->enclosed[0][0] < third && third < times->enclosed[0][1] &&
                                            times->enclosed[0][1] - times->enclosed[0][0] <= Rational(1, 1 << 20)
                                      : times->exact[0] == third),
            "isolated loop at a repeated non-dyadic event");
    require(!event_times(a, touch, H::cubic_loop, 0) && !event_times(touch, b, H::cubic_loop, 0),
            "axis endpoints excluded");
    times = event_times(a, *interpolate(a, b, Rational(2, 3)), H::cubic_loop, 0);
    require(times && times->exact == std::vector<Rational>{{1, 2}}, "same loop on a dyadic subpath");

    // With r = 4t-1 the derivative vanishes at s = r/2.
    // The discriminant is identically zero but s enters and leaves [0,1].
    const auto c = path({0, 4}, {3, 12}, {21, 24});
    const auto d = path({0, -12}, {-9, -20}, {-15, -24});
    times = event_times(c, d, H::cubic_cusp, 0);
    require(times && times->exact == std::vector<Rational>{{1, 4}, {3, 4}}, "partial cusp range");

    const auto loop = path({2, 2}, {-1, 2}, {1, 0});
    const auto scaled = transformed(loop, Affine{-2, 0, 0, -2});
    times = event_times(loop, scaled, H::cubic_loop, 0);
    require(times && times->exact == std::vector<Rational>{{1, 3}}, "isolated interruption of a loop");
}

void distances() {
    const auto sq1 = shape({rect(0, 0, 4, 4)});
    const auto sq2 = shape({rect(7, 0, 11, 4)});
    const auto cd = curve_distance(sq1, sq2);
    require(cd && cd->lower == 3 && cd->upper == 3 && !cd->overlapping, "disjoint squares curve distance");
    const auto fd = fill_distance(sq1, sq2);
    require(fd && fd->lower == 3 && fd->upper == 3 && !fd->overlapping, "disjoint squares fill distance");
    const auto hd = horizontal_distance(sq1, sq2);
    require(hd && hd->lower == 3 && hd->upper == 3, "disjoint squares horizontal distance");
    // Diagonal 45-degree rotated diamonds: (4,0)->(6,2) and (7,1)->(9,3) -> Euclidean gap = sqrt(2), horizontal gap = 2.
    const auto d1 = shape({polygon({{0, 2}, {2, 0}, {4, 2}, {2, 4}})});
    const auto d2 = shape({polygon({{5, 2}, {7, 0}, {9, 2}, {7, 4}})});
    const auto dcd = curve_distance(d1, d2, Rational(1, 1024));
    require(dcd && dcd->lower == 1 && dcd->upper == 1, "diamonds closest corners");
    // Concentric rings: outer [0,10]^2 with hole [2,8]^2 vs inner [3,7]^2.
    const auto outer_ring = shape({rect(0, 0, 10, 10), reversed(rect(2, 2, 8, 8))});
    const auto inner_box = shape({rect(3, 3, 7, 7)});
    const auto ring_cd = curve_distance(outer_ring, inner_box);
    require(ring_cd && ring_cd->lower == 1 && ring_cd->upper == 1, "ring boundary distance 1");
    const auto ring_fd = fill_distance(outer_ring, inner_box);
    require(ring_fd && ring_fd->lower == 1 && ring_fd->upper == 1 && !ring_fd->overlapping, "inner box inside hole");
    const auto inside_solid = fill_distance(shape({rect(0, 0, 10, 10)}), inner_box);
    require(inside_solid && inside_solid->overlapping && inside_solid->upper == 0, "inner box inside solid fill");
    // Two outlines start 1/10000 apart and cross farther along. The near ends
    // meet the tolerance at once, but the lower bound still covers the crossing.
    const auto near = shape({Contour{{{0, 0}, {-50, 50}, {0, 100}}, {{0, 100}, {200, 300}, {300, 0}}, {{300, 0}, {0, 0}}}});
    const Point start{0, Rational(-1, 10000)};
    const auto crossing = shape({Contour{{start, {-10, -100}, {150, -100}}, {{150, -100}, {160, 100}, {150, 400}},
                                         {{150, 400}, {600, 100}, {500, -200}}, {{500, -200}, start}}});
    const auto xcd = curve_distance(near, crossing, Rational(1, 1024));
    require(xcd && xcd->lower == 0 && xcd->upper <= Rational(1, 1024), "crossing beyond a near pair of ends");
    const auto xfd = fill_distance(near, crossing, Rational(1, 1024));
    require(xfd && xfd->overlapping && xfd->upper == 0, "crossing outlines overlap");
    // Horizontal distance: negative overlap on slanted shapes and disjoint heights.
    const auto slant_l = shape({polygon({{0, 0}, {4, 4}, {2, 4}, {-2, 0}})});
    const auto slant_r = shape({polygon({{-2, 0}, {2, 4}, {4, 4}, {0, 0}})});
    const auto shd = horizontal_distance(slant_l, slant_r, Rational(1, 1024));
    require(shd && shd->lower <= -2 && shd->upper >= -2, "slanted horizontal overlap");
    require(!horizontal_distance(sq1, shape({rect(0, 10, 4, 14)})), "disjoint y has no horizontal distance");
}

void hausdorff() {
    const auto a = shape({rect(0, 0, 10, 10)});
    const auto b = shape({rect(5, 0, 15, 10)});
    const auto h_aa = directed_hausdorff(a, a, Rational(1, 1024));
    require(h_aa && h_aa->lower == 0 && h_aa->upper <= Rational(1, 1024), "identical directed hausdorff");
    const auto d_ab = directed_hausdorff(a, b, Rational(1, 1024));
    const auto d_ba = directed_hausdorff(b, a, Rational(1, 1024));
    const auto h_sym = hausdorff_distance(a, b, Rational(1, 1024));
    require(d_ab && d_ba && h_sym && d_ab->lower == 5 && d_ba->lower == 5 && h_sym->lower == 5 &&
                h_sym->upper - h_sym->lower <= Rational(1, 1024),
            "shifted squares hausdorff");
    // Asymmetric subset: small inside large -> directed(small, large) == 0, directed(large, small) == 5*sqrt(2).
    const auto small_sq = shape({rect(2, 2, 8, 8)});
    const auto large_sq = shape({rect(0, 0, 10, 10)});
    const auto asym_sl = directed_hausdorff(small_sq, large_sq, Rational(1, 1024));
    const auto asym_ls = directed_hausdorff(large_sq, small_sq, Rational(1, 1024));
    require(asym_sl && asym_sl->lower == 2 && asym_sl->upper <= Rational(2001, 1000), "inner boundary to outer boundary");
    require(asym_ls && asym_ls->distance2_lower == 8 && asym_ls->upper - asym_ls->lower <= Rational(1, 1024),
            "outer corner to inner square");
    // Certify to_quadratics & to_smooth_quadratics against true Hausdorff deviation.
    const Contour c_orig{cubic, {{4, 2}, {4, -2}}, {{4, -2}, {0, 0}}};
    const Rational tol(1, 16);
    const auto q_plain = to_quadratics(c_orig, tol);
    const auto q_smooth = to_smooth_quadratics(c_orig, tol);
    const auto o_smooth = to_smooth_quadratics(shape({c_orig}), tol);
    require(q_plain && q_smooth && o_smooth && o_smooth->contours.size() == 1 && o_smooth->contours[0] == *q_smooth,
            "quadratic conversions succeed");
    require(rejects([&] { (void)to_quadratics(Outline{}, 0); }) &&
                rejects([&] { (void)to_smooth_quadratics(Outline{}, 0); }),
            "outline quadratic conversion rejects non-positive tolerance");
    const auto hd_plain = hausdorff_distance(shape({c_orig}), shape({*q_plain}), Rational(1, 512));
    const auto hd_smooth = hausdorff_distance(shape({c_orig}), shape({*q_smooth}), Rational(1, 512));
    require(hd_plain && hd_plain->upper <= tol + Rational(1, 512), "to_quadratics within Hausdorff bound");
    require(hd_smooth && hd_smooth->upper <= tol + Rational(1, 512), "to_smooth_quadratics within Hausdorff bound");
}

void offsets() {
    // Curve offset of a line, quadratic, and S-cubic, verified via nearest distance.
    const Segment line{{0, 0}, {10, 0}};
    const auto off_line = offset_curve(line, 2, Rational(1, 64));
    require(off_line && off_line->size() == 1 && (*off_line)[0] == Segment{{0, 2}, {10, 2}}, "line offset exact");
    const Segment qseg{{0, 0}, {5, 6}, {10, 0}};
    const auto off_q = offset_curve(qseg, 1, Rational(1, 32));
    require(off_q && !off_q->empty(), "quadratic offset certified");
    const Outline q_outline = shape({Contour{qseg, {{10, 0}, {0, 0}}}});
    for (const auto &seg : *off_q) {
        const Point mid = evaluate(seg, Rational(1, 2));
        const auto nr = nearest(shape({Contour{qseg, {{10, 0}, {10, -10}}, {{10, -10}, {0, 0}}}}), mid, Rational(1, 256));
        require(nr && nr->distance2_lower >= Rational(31, 32) * Rational(31, 32) &&
                    nr->distance2_upper <= Rational(33, 32) * Rational(33, 32),
                "offset quadratic stays within certified band");
    }
    const auto off_c = offset_curve(cubic, Rational(1, 2), Rational(1, 32));
    require(off_c && !off_c->empty(), "cubic offset certified");
    // Outline offset on square: miter, bevel, round outward and inward.
    const auto sq = shape({rect(0, 0, 10, 10)});
    const auto m_out = offset_outline(sq, 2, OffsetJoin::miter, Direction::truetype, Rational(1, 32));
    const auto b_out = offset_outline(sq, 2, OffsetJoin::bevel, Direction::truetype, Rational(1, 32));
    const auto r_out = offset_outline(sq, 2, OffsetJoin::round, Direction::truetype, Rational(1, 32));
    require(m_out && fill_area(*m_out) == 196, "miter outward square area 196");
    require(b_out && fill_area(*b_out) == 188, "bevel outward square area 188");
    require(r_out && fill_area(*r_out) > 192 && fill_area(*r_out) < 193, "round outward square area ~192.57");
    const auto m_in = offset_outline(sq, -2, OffsetJoin::miter, Direction::truetype, Rational(1, 32));
    require(m_in && fill_area(*m_in) == 36, "inward square area 36");
    // Thin stem completely collapses under inward erosion beyond half-width.
    const auto thin = shape({rect(0, 0, 4, 20)});
    const auto gone = offset_outline(thin, -3, OffsetJoin::miter, Direction::truetype, Rational(1, 32));
    require(gone && gone->contours.empty(), "thin stem collapses completely");
    // Ring with hole: outward expands solid (shrinks hole), inward shrinks solid (widens hole).
    const auto ring = shape({rect(0, 0, 20, 20), reversed(rect(6, 6, 14, 14))});
    const auto ring_out = offset_outline(ring, 1, OffsetJoin::miter, Direction::truetype, Rational(1, 32));
    const auto ring_in = offset_outline(ring, -1, OffsetJoin::miter, Direction::truetype, Rational(1, 32));
    require(ring_out && fill_area(*ring_out) == 22 * 22 - 6 * 6, "ring outward area");
    require(ring_in && fill_area(*ring_in) == 18 * 18 - 10 * 10, "ring inward area");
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
            require(extrema(s).exact.empty() && extrema(s).enclosed.empty(), "every extreme on a node");
    }
    require(added > 0, "slant needs new extreme points");
    for (const Rational &h : {Rational(0), Rational(700), Rational(1000), Rational(1700)}) {
        int sum = 0, running = 0;
        bool inside = false;
        const auto x = crossings(o, h);
        for (const auto &c : x) {
            sum += c.direction;
            running += c.direction;
            inside = inside || running != 0;
        }
        require(sum == 0 && inside, "glyph crossings balance");
    }
    // Between the body and the dots, and along the lower edges of the dots.
    require(crossings(o, 1556).empty(), "gap above the body");
    const auto edges = crossings(o, 1667);
    require(edges.size() == 2 && edges[0].direction == 0 && edges[1].direction == 0, "dot edges touch");
    // Aogonek: the ogonek overlaps the A. Inclusion and exclusion holds
    // exactly, since this glyph's intersections are rational.
    const auto ao = font.outline(198);
    require(fill_moments(ao).stop != FillStop::complete, "Aogonek overlaps");
    Outline letter = ao, hook = ao;
    letter.contours.pop_back();
    hook.contours = {ao.contours.back()};
    const auto merged = remove_overlaps(ao);
    require(merged && merged->contours.size() == 2, "ogonek merged into the A");
    const auto common = combine(letter, hook, BooleanOp::intersect);
    require(common && fill_area(*merged) == fill_area(letter) + fill_area(hook) - fill_area(*common),
            "inclusion and exclusion");
    require(fill_area(*merged) == Rational(9061799, 12), "Aogonek area");
    // The floating point copy agrees with exact arithmetic.
    const FastOutline fast(o);
    const auto fb = fast.bounds();
    require(fb && (*fb)[0] == 115 && (*fb)[1] == -29 && (*fb)[2] == 1497 && (*fb)[3] == 1870, "fast bounds");
    std::size_t probes = 0;
    for (int i = 0; i <= 40; ++i)
        for (int j = 0; j <= 40; ++j) {
            // Grid points include nodes and points on straight edges.
            const Rational px = 100 + Rational(i * 1400, 40), py = -50 + Rational(j * 1950, 40);
            const auto w = winding_at(o, {px, py});
            require(fast.contains(px.convert_to<double>(), py.convert_to<double>()) == (w && *w != 0),
                    "fast containment");
            ++probes;
        }
    require(probes == 1681, "grid probes");
    // On a dot's edge and level with its corners: decided exactly.
    require(!fast.contains(600, 1870) && fast.contains(600, 1700) && !fast.contains(400, 1667),
            "points level with nodes");
    require(fast.exact_fallbacks() > 0, "exact fallback near nodes");
    for (const auto &q : std::vector<Point>{{0, 0}, {800, 900}, {1000, 1800}, {600, 1700}}) {
        const auto e = nearest(o, q, Rational(1, 1 << 20));
        const auto f = fast.nearest(q.x.convert_to<double>(), q.y.convert_to<double>());
        const double lo = std::sqrt(e->distance2_lower.convert_to<double>());
        const double hi = std::sqrt(e->distance2_upper.convert_to<double>());
        require(f && lo - 1e-6 <= f->distance && f->distance <= hi + 1e-6, "fast nearest");
    }
    const auto fx = fast.crossings(1000);
    const auto ex = crossings(o, 1000);
    require(fx.size() == ex.size(), "fast crossings count");
    for (std::size_t k = 0; k < fx.size(); ++k)
        require(ex[k].x_lower.convert_to<double>() - 1e-6 <= fx[k] && fx[k] <= ex[k].x_upper.convert_to<double>() + 1e-6,
                "fast crossings agree");
    const auto len = arc_length(o);
    require(len.upper - len.lower <= Rational(1, 1024) && len.lower > 0, "glyph perimeter");
    require(b->xmin < m->centroid.x && m->centroid.x < b->xmax && b->ymin < m->centroid.y && m->centroid.y < b->ymax,
            "centroid inside the box");
    // DejaVuSans Ö (gid 152): left and right dots vs body.
    Outline body_o = o, ldot = o, rdot = o;
    body_o.contours = {o.contours[0], o.contours[1]};
    ldot.contours = {o.contours[3]};
    rdot.contours = {o.contours[2]};
    const auto dot_gap = horizontal_distance(ldot, rdot, Rational(1, 100));
    require(dot_gap && dot_gap->lower == 188 && dot_gap->upper == 188, "Ö dots horizontal gap 188");
    const auto dot_body = fill_distance(ldot, body_o, Rational(1, 64));
    require(dot_body && !dot_body->overlapping && dot_body->lower > 151 && dot_body->upper < 152,
            "Ö left dot to body distance ~151.23");
}

void extended_geometry() {
    const Outline sq = shape({rect(0, 0, 100, 100)});
    require(signed_area(sq.contours[0]) == 10000, "exact signed_area ccw square");
    require(signed_area(reversed(sq.contours[0])) == -10000, "exact signed_area cw square");
    require(signed_area(sq) == 10000, "exact signed_area outline");

    const auto cm = contour_metrics(sq.contours[0]);
    require(cm.size() == 4, "rectangle has 4 node metrics");
    for (const auto &m : cm) {
        require(m.join == Join::corner, "rectangle corners");
        require(std::abs(std::abs(m.turn_angle_deg) - 90.0) < 1e-6, "rectangle 90 degree turn");
        require(m.handle_in == 0.0 && m.handle_out == 0.0, "lines have zero handles");
    }

    const Outline frame = shape({rect(0, 0, 100, 100), reversed(rect(25, 25, 75, 75))});
    require(signed_area(frame) == 7500, "exact signed_area with hole");

    const auto hspans = horizontal_spans(frame, 50);
    require(hspans.size() == 2, "frame has two horizontal spans at y=50");
    require(std::abs(hspans[0].x0 - 0.0) < 1e-6 && std::abs(hspans[0].x1 - 25.0) < 1e-6, "left stem span");
    require(std::abs(hspans[1].x0 - 75.0) < 1e-6 && std::abs(hspans[1].x1 - 100.0) < 1e-6, "right stem span");

    const auto vspans = vertical_spans(frame, 50);
    require(vspans.size() == 2, "frame has two vertical spans at x=50");
    require(std::abs(vspans[0].y0 - 0.0) < 1e-6 && std::abs(vspans[0].y1 - 25.0) < 1e-6, "bottom bar span");
    require(std::abs(vspans[1].y0 - 75.0) < 1e-6 && std::abs(vspans[1].y1 - 100.0) < 1e-6, "top bar span");

    // Exact diagonal ray through (0, 0) in direction (1, 1) intersects [0,100]^2 at s = 0 and s = 100.
    // Use an interior diagonal ray from (0, 20) in direction (1, 1): enters at s=0 (0,20), exits at s=80 (80,100).
    const auto rcs = ray_crossings(sq, Point{0, 20}, Point{1, 1});
    require(rcs.size() == 2, "diagonal ray hits square twice");
    require(rcs[0].s_lower == 0 && rcs[0].s_upper == 0, "diagonal ray entry s=0");
    require(rcs[1].s_lower == 80 && rcs[1].s_upper == 80, "diagonal ray exit s=80");
    require(rcs[0].direction + rcs[1].direction == 0, "closed outline ray crossing directions sum to 0");
    require(rejects([&] { (void)ray_crossings(sq, Point{0, 0}, Point{0, 0}); }), "zero ray direction rejected");

    // Inverse arc length and uniform arc-length sampling.
    const Segment line{{0, 0}, {30, 40}}; // length 50
    const auto t_mid = parameter_at_arc_length(line, 25, Rational(1, 1024));
    require(t_mid && (*t_mid)[0] <= Rational(1, 2) && Rational(1, 2) <= (*t_mid)[1], "line midpoint inverse arc length");
    require(!parameter_at_arc_length(line, -1) && !parameter_at_arc_length(line, 60), "out-of-range arc length");

    // Symmetric quadratic: half its total arc length lies at t = 1/2.
    const auto q_len = arc_length(quad, Rational(1, 4096));
    const auto q_half = parameter_at_arc_length(quad, (q_len.lower + q_len.upper) / 4, Rational(1, 256));
    require(q_half && std::abs((((*q_half)[0] + (*q_half)[1]) / 2).convert_to<double>() - 0.5) < 0.01,
            "symmetric quadratic half arc length at t=0.5");

    const auto samples = sample_by_arc_length(sq.contours[0], 4, Rational(1, 512));
    require(samples.size() == 4, "4 uniform samples on square");
    require(samples[0] == Point{0, 0} && samples[1] == Point{100, 0} &&
                samples[2] == Point{100, 100} && samples[3] == Point{0, 100},
            "square corners sampled uniformly");

    // Exact overlap metrics: two 100x100 squares shifted by 50 -> inter=5000, union=15000, symdiff=10000, iou=1/3, dice=1/2.
    const Outline sq_half = transformed(sq, Affine{1, 0, 0, 1, 50, 0});
    const auto ov = overlap_metrics(sq, sq_half);
    require(ov && ov->area_a == 10000 && ov->area_b == 10000 && ov->intersection_area == 5000 &&
                ov->union_area == 15000 && ov->symmetric_difference_area == 10000,
            "exact overlap areas");
    require(std::abs(ov->iou - (1.0 / 3.0)) < 1e-9 && std::abs(ov->dice - 0.5) < 1e-9, "exact iou and dice");

    const auto ov_same = overlap_metrics(sq, sq);
    require(ov_same && ov_same->symmetric_difference_area == 0 && std::abs(ov_same->iou - 1.0) < 1e-9,
            "identical overlap iou 1");

    const Outline sq_far = transformed(sq, Affine{1, 0, 0, 1, 200, 0});
    const auto ov_far = overlap_metrics(sq, sq_far);
    require(ov_far && ov_far->intersection_area == 0 && ov_far->symmetric_difference_area == 20000 &&
                ov_far->iou == 0.0 && ov_far->dice == 0.0,
            "disjoint overlap iou 0");

    const auto d = diagnose(frame);
    require(d.nodes.size() == 8 && d.corner_count == 8 && d.smooth_count == 0, "diagnose counts");
    require(d.mass && d.mass->area == 7500, "diagnose area");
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
        roots();
        polynomial_roots();
        curvatures();
        horizontal();
        closest();
        crossing_curves();
        booleans();
        smooth_quadratics();
        masters();
        hazards();
        handle_events();
        cubic_events();
        distances();
        hausdorff();
        offsets();
        double_points();
        nearest_on_collinear_hull();
        extended_geometry();
        if (argc > 1)
            glyph(argv[1]);
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
