#include "../fixtures/variable_font.hpp"
#include "deviation_curve.hpp"
#include <glyphometry/glyph_math.hpp>

#include <algorithm>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using namespace glyphometry;
using fixtures::VariableCase;
using fixtures::variable_font;
using R = DeviationRelation;

void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

template <class Exception, class F> void rejects(const F &operation) {
    try {
        operation();
    } catch (const Exception &) {
        return;
    }
    throw std::runtime_error("Expected a rejected operation");
}

void synthetic() {
    const VariableFont font(variable_font());
    const auto stem = font.glyph(1);
    DeviationOptions options;
    options.ranges = {{0, 0, 1}, {1, 0, 1}};
    options.threshold = 60;
    const auto exact = interpolation_deviation(stem, options).report.value();
    require(exact.cells == 4 && exact.vertices == 9 && exact.control_squared == 3600 &&
            exact.peak_squared == MeasureInterval{3600, 3600} && exact.relation == R::equal, "interior tent");
    const Rational half(1, 2);
    const auto &where = exact.location.value();
    require(where.normalized == std::vector<Rational>{half, half} && where.contour == 0,
            "normalized peak coordinates");
    require(font.space().preimage(0, half) == MeasureInterval{800, 800} &&
            font.space().preimage(1, half) == MeasureInterval{Rational(225, 2), Rational(225, 2)}, "user peak");

    const auto curved = VariableFont(variable_font(VariableCase::quadratic)).glyph(1);
    options.threshold = 31;
    const auto arc = interpolation_deviation(curved, options).report.value();
    require(arc.relation == R::below && arc.peak_squared == MeasureInterval{900, 900} &&
            arc.control_squared == 3600 && arc.location->parameter == MeasureInterval{half, half},
            "off-curve motion overstates actual deviation");
    std::reverse(options.ranges.begin(), options.ranges.end());
    options.threshold = 29;
    const auto reversed = interpolation_deviation(curved, options).report.value();
    require(reversed.relation == R::above && reversed.peak_squared == arc.peak_squared, "axis order");
    options.ranges = {{0, 0, 1}};
    options.fixed = {0, half};
    require(interpolation_deviation(curved, options).report->peak_squared == arc.peak_squared, "fixed slice");
    options.fixed.clear();
    require(interpolation_deviation(curved, options).report->peak_squared == MeasureInterval{}, "inactive axis");
    options.ranges = {{0, 0, half}, {1, 0, half}};
    const auto flat = interpolation_deviation(stem, options).report.value();
    require(flat.cells == 1 && flat.vertices == 4 && flat.control_squared == 0 && !flat.location, "knot-free box");
    options.ranges = {{0, 0, 1}, {1, 0, 1}};
    const auto composite = interpolation_deviation(font.glyph(2), options).report.value();
    require(composite.peak_squared == exact.peak_squared && composite.relation == R::above,
            "component knots participate");
    const auto discontinuous = VariableFont(variable_font(VariableCase::one_sided)).glyph(1);
    rejects<Unsupported>([&] { (void)interpolation_deviation(discontinuous, options); });
    const auto both = options.ranges;
    options.ranges.pop_back();
    require(interpolation_deviation(discontinuous, options).report->vertices == 2, "inactive one-sided tuple");
    options.ranges = both;
    options.ranges[0].upper = half;
    require(interpolation_deviation(discontinuous, options).report.has_value(), "closed continuous side");
}

void contracts() {
    const auto stem = VariableFont(variable_font()).glyph(1);
    DeviationOptions options;
    rejects<std::invalid_argument>([&] { (void)interpolation_deviation(stem, options); });
    for (const AxisInterval &range : {AxisInterval{0, 1, 0}, AxisInterval{1, 0, 1}, AxisInterval{0, -2, 0}}) {
        options.ranges = {range, {1, 0, 1}};
        rejects<std::invalid_argument>([&] { (void)interpolation_deviation(stem, options); });
    }
    options.ranges = {{0, 0, 1}, {1, 0, 1}};
    options.max_vertices = 8;
    const auto capped = interpolation_deviation(stem, options);
    require(!capped.report && capped.stop_reason == StopReason::work_limit, "vertex cap");
    options.max_vertices = 9;
    options.max_corner_controls = 39;
    require(!interpolation_deviation(stem, options).report, "corner memory cap");
    options.max_corner_controls = 40;
    ComparisonLimits limits;
    const auto full = interpolation_deviation(stem, options);
    require(full.report.has_value(), "caps are inclusive");
    limits.max_work = full.stats.work - 1;
    require(!interpolation_deviation(stem, options, limits).report, "no partial maximum");
    limits = {};
    limits.max_coordinate_bits = 16;
    options.ranges = {{0, 0, 1}};
    options.fixed = {0, Rational(-1, 65537)};
    const auto oversized = interpolation_deviation(stem, options, limits);
    require(!oversized.report && oversized.stop_reason == StopReason::coordinate_bits &&
            oversized.stats.max_input_bits == 17, "fixed coordinate bit limit");
    std::stop_source stop;
    stop.request_stop();
    require(interpolation_deviation(stem, options, {}, stop.get_token()).stop_reason == StopReason::cancelled,
            "cancellation");
}

void quartic_peaks() {
    const ComparisonLimits limits;
    WorkStats stats;
    const detail::ComparisonBudget budget{limits, {}, stats};
    const Segment arc{{Rational(8, 9), 0}, {Rational(11, 9), 0}, {Rational(5, 9), 0}};
    // x = 1 - (t-1/3)^2. The cubic derivative of x^2 has a non-dyadic
    // critical point. The threshold verdict must not depend on refinement.
    const Rational eps(1, boost::multiprecision::cpp_int(1) << 100);
    for (unsigned bits : {0u, 4u, 64u}) {
        for (int k : {-1, 0, 1}) {
            const auto peak = detail::curve_deviation(arc, 1 + k * eps, bits, budget);
            require(peak.relation == (k < 0 ? R::above : k > 0 ? R::below : R::equal), "exact critical sign");
            require(peak.squared.lower <= 1 && peak.squared.upper >= 1 &&
                    3 * peak.parameter.lower <= 1 && 3 * peak.parameter.upper >= 1, "non-dyadic maximum");
        }
    }
    // Q = (t-t^2,t/4). The interior maximum is at (3-sqrt(1/2))/4.
    const Segment irrational{{0, 0}, {Rational(1, 2), Rational(1, 8)}, {0, Rational(1, 4)}};
    const auto peak = detail::curve_deviation(irrational, Rational(1, 16), 48, budget);
    const auto &t = peak.parameter;
    const auto sign = [](const Rational &x) -> Rational { return 2 * (3 - 4*x) * (3 - 4*x) - 1; };
    require(peak.relation == R::above && t.upper < Rational(3, 4) &&
            sign(t.lower) >= 0 && sign(t.upper) <= 0, "irrational maximum");
    require(peak.squared.upper - peak.squared.lower <= Rational(1, 1LL << 48), "peak enclosure width");

    std::mt19937 rng(9876);
    const auto coordinate = [&] { return Rational(static_cast<int>(rng() % 201) - 100, 7); };
    for (unsigned n = 0; n < 256; ++n) {
        const Segment q{{coordinate(), coordinate()}, {coordinate(), coordinate()}, {coordinate(), coordinate()}};
        const auto bound = detail::curve_deviation(q, 100, 18, budget);
        require(bound.squared.upper - bound.squared.lower <= Rational(1, 1 << 18), "random peak width");
        for (unsigned i = 0; i <= 64; ++i) {
            const auto p = evaluate(q, Rational(i, 64));
            require(p.x*p.x + p.y*p.y <= bound.squared.upper, "sample above maximum");
        }
    }
}

void advances() {
    const VariableFont font(variable_font());
    const std::map<std::string, Rational> peak{{"wght", 800}, {"wdth", Rational(225, 2)}};
    require(font.font().default_advance(1) == 400 && font.advance(1) == 400 && font.advance(1, peak) == 470,
            "gvar advance");
    require(font.advance(1, {{"wght", 100}}) == 400, "equal phantom translations");
    require(font.advance(2, peak) == 1064, "composite advance uses both phantom points");
    rejects<std::out_of_range>([&] { (void)font.advance(3); });
}

} // namespace

int main() {
    try {
        synthetic();
        contracts();
        quartic_peaks();
        advances();
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
