#include <glyphometry/truetype_plan.hpp>

#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace glyphometry;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

void cyclic() {
    const Point a{0, 0}, b{2, 0}, c{2, 2}, d{0, 2};
    const std::vector<OutlinePoint> controls{{a, false}, {b, false}, {c, false}, {d, false}};
    const Contour expected{{{0, 1}, a, {1, 0}}, {{1, 0}, b, {2, 1}},
                           {{2, 1}, c, {1, 2}}, {{1, 2}, d, {0, 1}}};
    require(from_truetype_points(controls) == expected, "closing implied node");
    require(from_truetype_points({{a, false}, {b, true}, {d, true}}) == Contour{{d, a, b}, {b, d}},
            "last node starts an off-curve list");
    require(from_truetype_points({}).empty(), "empty list");

    Outline source;
    source.contours = {expected};
    const std::array inputs{source};
    const auto curves = quadratic_plan(inputs, 1);
    const auto result = truetype_plan(inputs, curves.plan.value(), 0);
    const auto &plan = result.plan.value();
    require(plan.implied_points == 4 && plan.stored_points == 4 && plan.masters.at(0).at(0) == controls,
            "all implied at zero error");

    auto other = source;
    other.contours[0][0].front() = other.contours[0][3].back() = {-1, 1};
    const std::array pair{source, other};
    const auto reduced = quadratic_plan(pair, 1);
    const auto exact = truetype_plan(pair, reduced.plan.value(), 0);
    const auto &both = exact.plan.value();
    require(both.stored_points == 5 && both.implied_points == 3, "one master requires a stored node");
    for (std::size_t m = 0; m < 2; ++m)
        require(from_truetype_points(both.masters[m][0]) == pair[m].contours.front(), "shared knot order");
    const auto loose = truetype_plan(pair, reduced.plan.value(), 1);
    require(loose.plan.value().stored_points == 4, "inclusive error at a moved endpoint");
}

void rounding() {
    const Point a{Rational(-3, 2), Rational(-1, 2)}, b{Rational(1, 2), Rational(3, 2)};
    Outline source;
    source.contours = {{{a, b}, {b, a}}};
    const std::array inputs{source};
    const auto q = quadratic_plan(inputs, 1).plan.value();
    const auto result = truetype_plan(inputs, q, 1);
    const std::vector<OutlinePoint> expected{{{-1, 0}, true}, {{1, 2}, true}};
    require(result.plan.value().masters.at(0).at(0) == expected, "half ties toward positive infinity");
    const auto bad = truetype_plan(inputs, q, Rational(7, 10));
    require(!bad.plan && bad.stop_reason == StopReason::none && bad.infeasible_contour == 0,
            "Euclidean tolerance, no feasible rounding");
}

void between_samples() {
    // This candidate collapses to the origin. The original reaches its
    // maximum norm 20/9 at t=1/3. Dyadic sampling misses that parameter.
    const Point zero{};
    Outline source;
    source.contours = {{{zero, {3, 4}, zero, zero}}};
    const std::array inputs{source};
    auto q = quadratic_plan(inputs, 10).plan.value();
    q.masters.front().contours.front().front()[1] = zero;
    q.ranges.front().error2 = 0; // A reported error must never be trusted.
    const Rational peak(20, 9);
    require(truetype_plan(inputs, q, peak).plan.has_value(), "equality at interior extremum");
    const Rational tiny(1, boost::multiprecision::cpp_int(1) << 120);
    require(!truetype_plan(inputs, q, peak - tiny).plan, "subpixel excursion at non-dyadic parameter");
    require(truetype_plan(inputs, q, peak + tiny).plan.has_value(), "positive clearance");

    const auto fine = quadratic_plan(inputs, Rational(1, 4)).plan.value();
    require(fine.ranges.at(0).count > 1 && truetype_plan(inputs, fine, 1).plan, "subdivision map");
    q.ranges[0].count = std::numeric_limits<std::size_t>::max();
    require(truetype_plan(inputs, q, 1).stop_reason == StopReason::incompatible_masters, "invalid range");
}

void limits() {
    Outline source;
    source.contours = {{{{0, 0}, {5, 9}, {7, 8}, {0, 0}}}};
    const std::array inputs{source};
    auto q = quadratic_plan(inputs, 1).plan.value();
    const auto expect = [&](ComparisonLimits settings, StopReason reason) {
        const auto result = truetype_plan(inputs, q, 1, settings);
        require(!result.plan && !result.infeasible_contour && result.stop_reason == reason, "budget stop");
    };
    expect({.max_work = 1}, StopReason::work_limit);
    expect({.max_certificate_pieces = 0}, StopReason::certificate_limit);
    expect({.max_coordinate_bits = 2}, StopReason::coordinate_bits);
    expect({.max_intermediate_bits = 0}, StopReason::intermediate_bits);
    std::stop_source stop;
    stop.request_stop();
    require(truetype_plan(inputs, q, 1, {}, stop.get_token()).stop_reason == StopReason::cancelled, "cancelled");
    require(truetype_plan({}, q, 1).stop_reason == StopReason::incompatible_masters, "missing source");
    q.masters[0].frame = "unrelated";
    expect({}, StopReason::incompatible_frames);
    q.masters[0].frame = source.frame;
    q.masters[0].units_per_em += 1;
    expect({}, StopReason::incompatible_units);
    q.masters[0] = source;
    expect({}, StopReason::incompatible_masters);
    q.masters[0].contours.front().clear();
    expect({}, StopReason::invalid_outline);
    try {
        (void)truetype_plan(inputs, q, -1);
        throw std::runtime_error("negative tolerance");
    } catch (const std::invalid_argument &) {}
}
} // namespace

int main() try {
    cyclic();
    rounding();
    between_samples();
    limits();
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
