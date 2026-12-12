#include <glyphometry/area.hpp>
#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>
#ifdef GLYPHOMETRY_TEST_VERIFY
#include <glyphometry/area_verifier.hpp>
#endif

#include <algorithm>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using namespace glyphometry;
using R = AreaRelation;

void check(bool ok, const char *what) {
    if (!ok)
        throw std::runtime_error(what);
}

Outline square() {
    const Point a{0, 0}, b{1, 0}, c{1, 1}, d{0, 1};
    Outline shape;
    shape.contours = {{{a, b}, {b, c}, {c, d}, {d, a}}};
    return shape;
}

void contracts() {
    const auto a = square();
    const Outline empty;
    const auto zero = area_model({empty, empty, empty, empty});
    check(zero.model && zero.model->contours.empty() && zero.model->total.classify() == R::equal, "empty sum");
    const AreaCell cell{a, a, a, a};
    const auto stationary = area_model(cell);
    check(stationary.model && stationary.model->total.classify(1) == R::equal, "stationary area");
    const auto &constant = stationary.model->total;
    check(constant.classify() == R::above && !constant.locate(2).location, "strict side");
    for (int i = 0; i < 4; ++i) {
        try {
            if (i == 0)
                (void)constant.locate(1, 65);
            else if (i == 3)
                (void)constant.extrema(65);
            else
                (void)constant.at(i == 1 ? -1 : 0, i == 2 ? 2 : 0);
            check(false, "invalid query accepted");
        } catch (const std::invalid_argument &) {}
    }
    auto b = a;
    const AreaCell mismatch{a, a, b, a};
    const auto reject = [&](StopReason reason) {
        const auto result = area_model(mismatch);
        check(!result.model && result.stop_reason == reason, "wrong invalid input result");
    };
    b.frame = "different";
    reject(StopReason::incompatible_frames);
    b = a;
    ++b.units_per_em;
    reject(StopReason::incompatible_units);
    b = a;
    b.contours.front().front() = elevate(b.contours.front().front());
    reject(StopReason::incompatible_masters);
    b.contours.front().pop_back();
    reject(StopReason::invalid_outline);
    b.contours.clear();
    reject(StopReason::incompatible_masters);

    std::stop_source source;
    source.request_stop();
    check(area_model(cell, {}, source.get_token()).stop_reason == StopReason::cancelled, "cancellation");
    ComparisonLimits limits;
    limits.max_work = stationary.stats.work - 1;
    const auto stopped = area_model(cell, limits);
    check(!stopped.model && stopped.stop_reason == StopReason::work_limit, "no partial model");
    limits = {};
    limits.max_intermediate_bits = 2;
    check(area_model(cell, limits).stop_reason == StopReason::intermediate_bits, "rational budget");
    limits = {};
    limits.max_certificate_pieces = 0;
    check(area_model(cell, limits).stop_reason == StopReason::certificate_limit, "surface budget");
#ifdef GLYPHOMETRY_TEST_VERIFY
    check(!verification::verify_area_model(cell, *stationary.model, {}, source.get_token()).accepted,
          "verifier cancellation");
    auto altered = *stationary.model;
    altered.contours[0].coefficients[1][1] += 1;
    check(!verification::verify_area_model(cell, altered).accepted, "altered mixed term");
    altered = *stationary.model;
    altered.total.coefficients[0][2] -= 1;
    check(!verification::verify_area_model(cell, altered).accepted, "altered total");
    altered.contours.clear();
    check(!verification::verify_area_model(cell, altered).accepted, "missing contour");
#endif
}

// The determinant of this matrix is (u+v-1)^2 + (uv-k)^2 - epsilon^2.
// Each matrix entry is bilinear, so interpolation gives that exact map.
Outline corner(const Outline &shape, int u, int v, const Rational &k, const Rational &epsilon) {
    const Rational a = u + v - 1, b = u * v - k;
    return transformed(shape, {a + epsilon, b, -b, a - epsilon, 11 * u, -3 * v});
}

AreaModel determinant(const Outline &shape, const Rational &k, const Rational &epsilon = 0) {
    const auto a = corner(shape, 0, 0, k, epsilon), b = corner(shape, 1, 0, k, epsilon);
    const auto c = corner(shape, 0, 1, k, epsilon), d = corner(shape, 1, 1, k, epsilon);
    const AreaCell cell{a, b, c, d};
    auto result = area_model(cell);
    check(result.model.has_value(), "valid cell rejected");
#ifdef GLYPHOMETRY_TEST_VERIFY
    check(verification::verify_area_model(cell, *result.model).accepted, "model replay");
#endif
    return std::move(*result.model);
}

void level_sets() {
    const auto box = square();
    const Rational tiny(1, boost::multiprecision::cpp_int(1) << 120);
    for (int i = 1; i <= 48; ++i) {
        const Rational k(i, 128);
        const auto f = determinant(box, k).total;
        check(f.classify() == (i <= 32 ? R::touches_from_above : R::above), "quartic minimum");
        check(f.classify(-tiny) == R::above, "positive perturbation");
        check(f.classify(tiny) == (i <= 32 ? R::crosses : R::above), "negative perturbation");
    }
    const auto tiny_loop = determinant(box, Rational(1, 8), Rational(1, 4096)).total;
    check(tiny_loop.classify() == R::crosses, "hidden reversal");
    const auto bounds = tiny_loop.extrema(36);
    const Rational true_min(-1, 4096 * 4096);
    check(bounds.minimum.lower <= true_min && bounds.minimum.upper >= true_min &&
              bounds.minimum.upper < 0 && bounds.minimum.upper - bounds.minimum.lower < Rational(1, 1LL << 33),
          "interior minimum enclosure");
    const Rational true_max = Rational(113, 64) + true_min;
    check(bounds.maximum == MeasureInterval{true_max, true_max}, "corner maximum");
    for (int i = 0; i <= 16; ++i)
        for (int j = 0; j <= 16; ++j)
            check(tiny_loop.at(Rational(i, 16), Rational(j, 16)) > 0, "grid control");
    const auto neg = determinant(reversed(box), Rational(1, 8)).total;
    check(neg.classify() == R::touches_from_below && neg.classify(tiny) == R::below, "negative winding");

    AreaSurface f;
    f.coefficients[1][1] = -1;
    check(f.classify() == R::touches_from_below && f.classify(Rational(-1, 4)) == R::touches_from_above,
          "boundary identically zero");
    // (u-v)^2 has a zero determinant along the whole interval.
    f.coefficients = {{{0, 0, 1}, {0, Rational(-1, 2), 0}, {1, 0, 0}}};
    check(f.classify() == R::touches_from_above && f.classify(1) == R::touches_from_below, "zero ridge");
    // (1-3u)^2 vanishes on a vertical line.
    const auto edge = transformed(box, {-2, 0, 0, -2});
    const auto ribbon = area_model({box, edge, box, edge});
    check(ribbon.model.has_value(), "one-axis ribbon");
    const auto interval = ribbon.model->total.locate(0, 40);
    const auto exact = ribbon.model->total.extrema(0);
    check(exact.minimum == MeasureInterval{0, 0} && exact.maximum == MeasureInterval{4, 4},
          "non-dyadic boundary minimum");
    check(interval.location && interval.location->u.lower * 3 < 1 && interval.location->u.upper * 3 > 1 &&
          interval.location->v.lower == 0, "one-axis touch");
}

void theta() {
    // Roboto U+0398, contour 0. Width is constant along the top edge.
    AreaSurface f;
    f.coefficients = {{{-63722, -70819, -77916},
                       {Rational(-142669, 2), Rational(-161939, 2), Rational(-181209, 2)},
                       {-57239, -69412, -81585}}};
    const Rational minimum(-823288249, 9648);
    const auto bounds = f.extrema();
    check(bounds.minimum == MeasureInterval{minimum, minimum} &&
              bounds.maximum == MeasureInterval{-57239, -57239}, "Theta extrema");
    check(f.at(Rational(25377, 2 * 21708), 1) == minimum &&
              f.classify(minimum) == R::touches_from_above && f.classify(-85000) == R::crosses,
          "Theta edge extremum exceeds all four corner magnitudes");
}

void curved_glyph(const char *path) {
    const Font font(path);
    const auto o = font.outline(font.mappings().at({0x00D6}));
    const Rational area = winding_moments(o).area;
    check(area != 0 && area == signed_area(o), "glyph reference");
    const auto model = determinant(o, Rational(1, 8));
    const auto &f = model.total;
    check(f.at(Rational(1, 3), Rational(2, 3)) == area * Rational(49, 5184), "off-grid glyph area");
    const auto hit = f.locate(0, 32);
    check(hit.relation == (area < 0 ? R::touches_from_below : R::touches_from_above) &&
              hit.location.has_value(), "irrational collapse");
    const auto &[u, v] = *hit.location;
    const Rational step(1, boost::multiprecision::cpp_int(1) << 32);
    check(u.upper - u.lower == step && v.upper - v.lower == step, "box width");
    const auto residual = [](const Rational &t) -> Rational { return 8 * t * (1 - t) - 1; };
    check(u.upper < Rational(1, 2) && residual(u.lower) < 0 && residual(u.upper) > 0 &&
              v.lower == 1 - u.upper && v.upper == 1 - u.lower, "box contains the exact solution");
    std::cout << "U+00D6 area " << area << " u [" << u.lower << ", " << u.upper << "] v ["
              << v.lower << ", " << v.upper << "]\n";
}

void differential() {
    std::mt19937 gen(173);
    const auto point = [&]() -> Point {
        return {Rational(int(gen() % 101) - 50, 1 + gen() % 9), Rational(int(gen() % 91) - 45, 1 + gen() % 7)};
    };
    for (unsigned trial = 0; trial < 80; ++trial) {
        std::array<Outline, 4> masters;
        for (auto &o : masters) {
            const Point a = point(), b = point(), c = point();
            o.contours = {{{a, b}, {b, point(), c}, {c, point(), point(), a}}};
            check(signed_area(o) == winding_moments(o).area, "mixed-degree signed area");
        }
        const auto &[a, b, c, d] = masters;
        const AreaCell cell{a, b, c, d};
        const auto result = area_model(cell);
        check(result.model.has_value(), "mixed-degree model");
#ifdef GLYPHOMETRY_TEST_VERIFY
        check(verification::verify_area_model(cell, *result.model).accepted, "independent quadrature");
#endif
        const auto &f = result.model->total;
        const Rational u(3, 7), v(7, 11);
        const auto left = interpolate(a, b, u), right = interpolate(c, d, u);
        check(left && right, "corresponding rows");
        const auto instance = interpolate(*left, *right, v);
        check(instance && f.at(u, v) == winding_moments(*instance).area, "off-grid direct integral");
        const auto swap = area_model({a, c, b, d});
        check(swap.model && f.classify() == swap.model->total.classify() &&
                  f.at(u, v) == swap.model->total.at(v, u), "axis symmetry");
    }
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    contracts();
    level_sets();
    theta();
    differential();
    curved_glyph(argv[1]);
}
