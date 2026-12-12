#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/support.hpp>

#include <array>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using namespace glyphometry;
using boost::multiprecision::cpp_int;

void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

Outline closed(const Segment &curve) {
    Outline shape;
    shape.contours = {{curve, {curve.back(), curve.front()}}};
    return shape;
}

DirectionalSupport project_y(const Outline &outline) {
    return directional_support(outline, {0, 1}).range.value();
}

void slanted_metrics() {
    Outline italic;
    const Point a{}, b{10, 0}, c{12, 8}, d{2, 8};
    italic.contours = {{{a, b}, {b, c}, {c, d}, {d, a}}};
    const auto result = directional_support(italic, {1, Rational(-1, 4)});
    check(result.range && result.stop_reason == StopReason::none && result.stats.certificate_pieces == 4,
          "account for flat segments and vertices");
    const auto &range = *result.range;
    check(range.minimum.value.compare(0) == 0 && range.maximum.value.compare(10) == 0,
          "projection in a slanted frame");
    check(range.width(0) == MeasureInterval{10, 10} && range.compare_width(10) == 0,
          "width at a rational threshold");
    const auto &left = range.minimum.locations, &right = range.maximum.locations;
    check(left.size() == 2 && left[0].segment == 0 && !left[0].whole_segment &&
          left[1].segment == 3 && left[1].whole_segment, "left extrema in traversal order");
    check(right.size() == 2 && right[0].segment == 1 && right[0].whole_segment &&
          right[1].segment == 2 && !right[1].whole_segment, "right extrema in traversal order");
    const auto reverse = directional_support(italic, {-2, Rational(1, 2)}).range.value();
    check(reverse.minimum.value.compare(-20) == 0 && reverse.maximum.value.compare(0) == 0,
          "negative rescaling swaps the supporting lines");
}

void polynomial_degrees() {
    const Segment quad{{0, 0}, {1, 1}, {2, -1}};
    const Rational third(1, 3);
    for (const auto &curve : {quad, elevate(quad)}) {
        const auto cap = project_y(closed(curve));
        check(cap.minimum.value.compare(-1) == 0 && cap.maximum.value.bounds(0) == MeasureInterval{third, third},
              "exact quadratic under degree elevation");
        check(cap.maximum.locations.size() == 1 && cap.maximum.locations[0].parameter.compare(third) == 0,
              "quadratic location");
    }

    // p(t) = -(3t-1)^2 (10-9t). Its maximum touches zero at 1/3.
    const auto cubic = project_y(closed({{0, -10}, {1, 13}, {2, -12}, {3, -4}}));
    check(cubic.maximum.value.compare(0) == 0 && cubic.maximum.value.bounds() == MeasureInterval{0, 0},
          "perfect square radicand yields an exact rational");
    check(cubic.maximum.locations.size() == 1 &&
          cubic.maximum.locations[0].parameter.bounds(0) == MeasureInterval{third, third},
          "exact cubic tangency");

    // t(t-1/2)(t-1) has two interior extrema at 1/2 +/- sqrt(1/12).
    const Segment wave{{0, 0}, {1, Rational(1, 6)}, {2, Rational(-1, 6)}, {3, 0}};
    const auto w = project_y(closed(wave));
    check(w.minimum.value.compare(SupportValue{0, Rational(1, 432), true}) == 0 &&
          w.maximum.value.compare(SupportValue{0, Rational(1, 432)}) == 0, "opposite irrational extrema");
    check(w.minimum.locations.at(0).parameter.compare(SupportValue{Rational(1, 2), Rational(1, 12)}) == 0 &&
          w.maximum.locations.at(0).parameter.compare(SupportValue{Rational(1, 2), Rational(1, 12), true}) == 0,
          "two derivative roots in one cubic");
    check(w.compare_width(Rational(96, 1000)) > 0 && w.compare_width(Rational(97, 1000)) < 0,
          "width comparison with two radicals");
    for (unsigned bits : {0u, 1u, 31u, 64u}) {
        const auto width = w.width(bits);
        check(width.upper - width.lower <= Rational(1, cpp_int(1) << bits) &&
              width.lower >= 0 && 108 * width.lower * width.lower < 1 && 108 * width.upper * width.upper > 1,
              "width encloses sqrt(1/108)");
    }
}

void close_competitors() {
    // p(t) = t - t^3 peaks at sqrt(1/3). Ties and order must not depend
    // on the number of displayed fractional bits.
    const auto arch = closed({{0, 0}, {1, Rational(1, 3)}, {2, Rational(2, 3)}, {3, 0}});
    auto two = arch;
    two.contours.push_back(reversed(arch.contours[0]));
    const auto ties = project_y(two);
    check(ties.maximum.value.compare(SupportValue{0, Rational(4, 27)}) == 0 &&
          ties.maximum.locations.size() == 2 && ties.maximum.locations[0].contour == 0 &&
          ties.maximum.locations[1].contour == 1, "tie between reversed cubic segments");

    const Rational tiny(1, cpp_int(1) << 400);
    const auto moved = transformed(arch, {1, 0, 0, 1, 0, tiny});
    two.contours[1] = moved.contours.front();
    const auto better = project_y(two);
    check(better.maximum.locations.size() == 1 && better.maximum.locations.front().contour == 1 &&
          better.maximum.value.compare(ties.maximum.value) > 0 &&
          ties.maximum.value.compare(better.maximum.value) < 0, "separate extrema 2^-400 apart");
    check(better.maximum.value.bounds(64) == ties.maximum.value.bounds(64), "indistinguishable rounded values");

    const SupportValue left{Rational(-3, 7), 2}, right{Rational(-5, 7), 3};
    check(left.compare(right) < 0 && right.compare(left) > 0, "distinct radicals and offsets");
    const SupportValue less{1, Rational(9, 4), true};
    check(less.compare(SupportValue{-1, Rational(1, 4)}) == 0, "equal values in different representations");
}

void independent_ranges() {
    // The existing axis bounds isolate derivative roots and clip Bezier
    // control hulls. Compare against them after an exact change of frame.
    std::mt19937 rng(7741);
    const auto scalar = [&]() -> Rational {
        const int n = static_cast<int>(rng() % 61) - 30;
        return {n, 1 + rng() % 5};
    };
    const Rational tolerance(1, 4096);
    for (int i = 0; i < 160; ++i) {
        const Point axis{scalar(), Rational(1 + rng() % 11, 3)};
        Outline shape;
        for (int degree : {1, 2, 3}) {
            Segment curve;
            for (int k = 0; k <= degree; ++k)
                curve.push_back({scalar(), scalar()});
            shape.contours.push_back(closed(curve).contours.front());
        }
        const auto independent = bounds(transformed(shape, {axis.x, 0, axis.y, 0}), tolerance).value();
        const auto range = directional_support(shape, axis).range.value();
        check(range.minimum.value.compare(independent.xmin) >= 0 &&
              range.minimum.value.compare(independent.xmin + tolerance) <= 0 &&
              range.maximum.value.compare(independent.xmax) <= 0 &&
              range.maximum.value.compare(independent.xmax - tolerance) >= 0, "axis solver disagreement");
        for (const auto *extreme : {&range.minimum, &range.maximum}) {
            for (const auto &hit : extreme->locations) {
                const auto &s = shape.contours.at(hit.contour).at(hit.segment);
                const auto t = hit.parameter.bounds(20);
                check(t.lower >= 0 && t.upper <= 1, "parameter outside curve");
                if (t.lower == t.upper) {
                    const Point p = evaluate(s, t.lower);
                    check(extreme->value.compare(axis.x * p.x + axis.y * p.y) == 0, "rational witness");
                } else {
                    const auto slope = [&](const Rational &u) -> Rational {
                        const Point d = tangent(s, u);
                        return axis.x * d.x + axis.y * d.y;
                    };
                    check(slope(t.lower) * slope(t.upper) < 0, "stationary parameter bracket");
                }
            }
        }
    }
}

// A TrueType outline has degree at most two. Every extremum and
// parameter is rational, so all reported locations can be replayed.
void inventory(const char *path) {
    const Font font(path);
    const std::array<Point, 3> directions{Point{1, 0}, Point{0, 1}, Point{1, Rational(-1, 4)}};
    std::size_t empty = 0, queries = 0, hits = 0, flat = 0, interior = 0;
    for (std::size_t i = 0; i < font.glyph_count(); ++i) {
        const auto glyph = font.outline(static_cast<GlyphId>(i));
        empty += glyph.contours.empty();
        for (const auto &d : directions) {
            const auto query = directional_support(glyph, d);
            const auto box = bounds(transformed(glyph, {d.x, 0, d.y, 0}));
            check(query.stop_reason == StopReason::none && query.range.has_value() == box.has_value(),
                  "missing glyph range");
            if (!box)
                continue;
            ++queries;
            const auto &range = *query.range;
            check(box->exact && range.minimum.value.compare(box->xmin) == 0 &&
                  range.maximum.value.compare(box->xmax) == 0 && range.compare_width(box->xmax - box->xmin) == 0,
                  "projected TrueType range");
            const auto project = [&](const Point &p) -> Rational { return d.x * p.x + d.y * p.y; };
            for (const auto *side : {&range.minimum, &range.maximum}) {
                for (const auto &hit : side->locations) {
                    ++hits;
                    const auto &curve = glyph.contours.at(hit.contour).at(hit.segment);
                    const auto t = hit.parameter.bounds();
                    check(t.lower == t.upper && t.lower >= 0 && t.lower < 1, "TrueType parameter");
                    check(side->value.compare(project(evaluate(curve, t.lower))) == 0, "TrueType witness");
                    if (t.lower > 0) {
                        ++interior;
                        check(project(tangent(curve, t.lower)) == 0, "nonzero projected derivative");
                    }
                    if (hit.whole_segment) {
                        ++flat;
                        for (const auto &control : curve)
                            check(side->value.compare(project(control)) == 0, "nonconstant projection");
                    }
                }
            }
        }
    }
    std::cout << "glyphs=" << font.glyph_count() << " empty=" << empty << " queries=" << queries
              << " hits=" << hits << " flat=" << flat << " interior=" << interior << '\n';
}

void contracts() {
    const Point up{0, 1};
    const auto empty = directional_support({}, up);
    check(!empty.range && empty.stop_reason == StopReason::none, "empty trace");
    const auto shape = closed({{0, 0}, {1, 3}, {2, 0}});
    auto open = shape;
    open.contours.front().pop_back();
    check(directional_support(open, up).stop_reason == StopReason::invalid_outline, "open trace");
    for (int i = 0; i < 4; ++i) {
        try {
            if (i == 0)
                (void)directional_support(shape, {});
            if (i == 1)
                (void)SupportValue{0, -1}.compare(0);
            if (i == 2)
                (void)SupportValue{}.bounds(65);
            if (i == 3)
                (void)DirectionalSupport{}.width(65);
            check(false, "expected invalid argument");
        } catch (const std::invalid_argument &) {}
    }
    ComparisonLimits limits;
    limits.max_work = directional_support(shape, up).stats.work - 1;
    const auto stopped = directional_support(shape, up, limits);
    check(!stopped.range && stopped.stop_reason == StopReason::work_limit, "last work visit");
    limits = {};
    limits.max_coordinate_bits = 8;
    check(directional_support(shape, {256, 0}, limits).stop_reason == StopReason::coordinate_bits,
          "large direction");
    limits = {};
    limits.max_intermediate_bits = 2;
    check(directional_support(shape, up, limits).stop_reason == StopReason::intermediate_bits, "intermediate bits");
    limits = {};
    limits.max_certificate_pieces = 2;
    check(directional_support(shape, up, limits).stop_reason == StopReason::certificate_limit, "large tie set");
    auto initial_ties = closed({{0, 0}, {1, 0}, {2, 0}});
    initial_ties.contours.push_back({{{0, 0}, {0, 0}}});
    initial_ties.contours.push_back({{{0, -1}, {0, 1}}, {{0, 1}, {0, -1}}});
    check(directional_support(initial_ties, up, limits).range.has_value(), "discarded ties consume no final slots");
    std::stop_source source;
    source.request_stop();
    const auto cancel = directional_support(shape, up, {}, source.get_token());
    check(!cancel.range && cancel.stop_reason == StopReason::cancelled, "cancellation");
}
} // namespace

int main(int argc, char **argv) {
    try {
        slanted_metrics();
        polynomial_degrees();
        close_competitors();
        independent_ranges();
        contracts();
        if (argc == 2)
            inventory(argv[1]);
        else if (argc != 1)
            return 2;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
