#include "../fixtures/variable_font.hpp"
#include <glyphometry/deviation.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using namespace glyphometry;
using fixtures::variable_font;
using fixtures::VariableCase;
using Relation = DeviationRelation;

void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

template <class Exception = std::invalid_argument, class F>
void rejects(const F &f) {
    try {
        f();
    } catch (const Exception &) {
        return;
    }
    throw std::runtime_error("expected rejection");
}

void rotation() {
    const VariableFont font(variable_font(VariableCase::rotated));
    const auto pair = font.glyph(2);
    const std::array<Rational, 2> zero{};
    const auto exact = pair.at(zero);
    require(exact.contours.at(1).at(0) == Segment{{740, 40}, {240, 40}}, "OpenType matrix order");
    for (auto precision : {OutlinePrecision::fixed_26_6, OutlinePrecision::binary32})
        require(pair.sample(zero, {precision}).contours == exact.contours, "rotation in sampled outlines");
    const FixedGlyph program(pair, 16);
    require(program.scale() == 1024 && program.units_per_em() == 1000 && program.point_count() == 10 &&
            program.glyph_id() == 2 && program.axis_count() == 2 && program.ends().size() == 2 &&
            program.ends()[0] == 4 && program.ends()[1] == 9, "stored layout");
    std::array<FixedPoint, 10> points{};
    program.evaluate(std::array<std::int16_t, 2>{}, points);
    require(points[5] == FixedPoint{740 * 1024, 40 * 1024} && points[6] == FixedPoint{240 * 1024, 40 * 1024},
            "compiled rotation");
}

void rounded() {
    const FixedGlyph fixed(VariableFont(variable_font()).glyph(1));
    LatticeOptions query{0, 0, 16384, {}, Rational(1, 128)};
    const auto r = lattice_deviation(fixed, query).report.value();
    // At tick 32 the right edge is displaced by 100/512 units.
    // This is exactly halfway between two 26.6 positions.
    require(r.vertices == 16385 && r.cells == 16384 && r.relation == Relation::equal &&
            r.peak_squared == MeasureInterval{Rational(1, 16384), Rational(1, 16384)} &&
            r.location->normalized[0] == Rational(1, 512), "interior half step");
    query.threshold -= Rational(1, 1 << 24);
    require(lattice_deviation(fixed, query).report->relation == Relation::above, "threshold just below");
    query.threshold += Rational(2, 1 << 24);
    require(lattice_deviation(fixed, query).report->relation == Relation::below, "threshold just above");
    query.last = 1;
    const auto adjacent = lattice_deviation(fixed, query).report.value();
    require(adjacent.vertices == 2 && adjacent.control_squared == 0 && !adjacent.location, "adjacent ticks");
    query.first = -16384;
    query.last = 16384;
    const auto empty = lattice_deviation(FixedGlyph(VariableFont(variable_font()).glyph(0)), query).report.value();
    require(empty.vertices == 32769 && empty.peak_squared.upper == 0 && !empty.location, "empty full axis");
}

void curves() {
    const FixedGlyph fixed(VariableFont(variable_font(VariableCase::quadratic)).glyph(1));
    LatticeOptions q{0, 0, 16384, {0, 8192}, 30};
    // At tick 8191 the height has already rounded to 60. The small
    // horizontal residual makes the peak strictly exceed 30, although
    // at tick 8192 the error is exactly 30. On this arc the residual
    // is (50t/8192, 120t(1-t)). Isolate the root near one half.
    q.bits = 56;
    const auto r = lattice_deviation(fixed, q).report.value();
    const auto &t = r.location.value().parameter;
    const auto derivative = [](const Rational &u) -> Rational {
        return Rational(5000, 8192 * 8192) + 28800 * (1 - u) * (1 - 2 * u);
    };
    require(r.relation == Relation::above && r.control_squared == 3600 + Rational(625, 8192 * 8192) &&
            r.peak_squared.lower > 900 && r.peak_squared.upper < 900 + Rational(1, 100000) &&
            t.lower >= Rational(1, 2) && t.upper < Rational(3, 4) && derivative(t.lower) >= 0 &&
            derivative(t.upper) <= 0, "continuous quadratic maximum");
    const FixedGlyph jump(VariableFont(variable_font(VariableCase::one_sided)).glyph(1));
    q.first = 8191;
    q.last = 8193;
    q.threshold = 29;
    const auto peak = lattice_deviation(jump, q).report.value();
    require(peak.relation == Relation::above && peak.location->normalized[0] == Rational(1, 2),
            "encoded jump at peak");
}

void agreement() {
    std::mt19937 generator(1701);
    for (auto variant : {VariableCase::standard, VariableCase::implied, VariableCase::quadratic,
                         VariableCase::coincident, VariableCase::attached, VariableCase::scaled, VariableCase::rotated}) {
        const VariableFont font(variable_font(variant));
        for (unsigned i = 0; i < 16; ++i) {
            const auto glyph = font.glyph(i % 3 == 0 ? 1 : 2);
            const unsigned scale = i % 2 ? 16 : 1;
            const auto fast = font.fixed_glyph(glyph.glyph_id(), scale);
            const FixedGlyph converted(glyph, scale);
            const auto tick = [&] { return static_cast<std::int16_t>(static_cast<int>(generator() % 32769) - 16384); };
            LatticeOptions q;
            q.axis = (i / 2) % 2;
            q.first = i < 4 ? 8179 : std::min<std::int16_t>(tick(), 16352);
            q.last = static_cast<std::int16_t>(q.first + 4 + generator() % 29);
            q.fixed = {tick(), tick()};
            std::vector<FixedPoint> direct(fast.point_count()), original(converted.point_count());
            fast.evaluate(q.fixed, direct);
            converted.evaluate(q.fixed, original);
            require(direct == original && fast.evaluation_work() == converted.evaluation_work() &&
                    std::ranges::equal(fast.ends(), converted.ends()) &&
                    std::ranges::equal(fast.flags(), converted.flags()), "direct and converted programs differ");
            q.threshold = Rational(i % 5, 256);
            q.bits = 32;
            DeviationOptions model;
            model.ranges = {{q.axis, Rational(q.first, 16384), Rational(q.last, 16384)}};
            model.fixed = {Rational(q.fixed[0], 16384), Rational(q.fixed[1], 16384)};
            model.bits = q.bits;
            model.threshold = q.threshold;
            std::vector<AxisSample> probes;
            for (int k = q.first + 1; k < q.last; ++k)
                probes.push_back({q.axis, Rational(k, 16384)});
            const auto ref = sampled_deviation(glyph, model, {OutlinePrecision::fixed_26_6, scale}, probes).report.value();
            const auto got = lattice_deviation(fast, q).report.value();
            require(ref.vertices == got.vertices && ref.control_squared == got.control_squared &&
                    ref.relation == got.relation && ref.peak_squared.lower <= got.peak_squared.upper &&
                    ref.peak_squared.upper >= got.peak_squared.lower &&
                    got.peak_squared.upper - got.peak_squared.lower <= Rational(1, 1LL << 32), "rational replay");
            if (got.location) {
                const auto &at = got.location->normalized;
                const auto t = at.at(q.axis);
                require(denominator(Rational(16384 * t)) == 1 && t > model.ranges[0].lower &&
                        t < model.ranges[0].upper && at[1 - q.axis] == model.fixed[1 - q.axis], "witness location");
            }
        }
    }
}

void invalid() {
    const VariableFont font(variable_font());
    const auto glyph = font.glyph(1);
    rejects<std::out_of_range>([&] { (void)font.fixed_glyph(3); });
    rejects([&] { (void)font.fixed_glyph(1, 0); });
    rejects([&] { (void)font.fixed_glyph(1, 66); });
    const FixedGlyph fast(glyph);
    rejects([&] { (void)FixedGlyph(glyph, 0); });
    rejects([&] { (void)FixedGlyph(glyph, 66); });
    std::array<FixedPoint, 5> out{};
    rejects([&] { fast.evaluate({}, out); });
    rejects([&] { fast.evaluate(std::array<std::int16_t, 2>{0, 0}, {}); });
    rejects([&] { fast.evaluate(std::array<std::int16_t, 2>{-16385, 0}, out); });
    const auto query = LatticeOptions{0, 0, 16384, {}, 0};
    for (int i = 0; i != 6; ++i) {
        auto q = query;
        switch (i) {
        case 0: q.first = q.last; break;
        case 1: q.axis = 2; break;
        case 2: q.bits = 65; break;
        case 3: q.fixed = {0}; break;
        case 4: q.threshold = -1; break;
        case 5: q.last = 16385; break;
        }
        rejects([&] { (void)lattice_deviation(fast, q); });
    }
    const auto stopped = [&](ComparisonLimits limits, StopReason reason, std::stop_token stop = {}) {
        const auto r = lattice_deviation(fast, query, limits, stop);
        require(!r.report && r.stop_reason == reason, "partial report on stop");
    };
    stopped({.max_work = 1000}, StopReason::work_limit);
    stopped({.max_contours = 0}, StopReason::contour_limit);
    stopped({.max_segments = 1}, StopReason::segment_limit);
    stopped({.max_intermediate_bits = 4}, StopReason::intermediate_bits);
    stopped({.max_coordinate_bits = 14}, StopReason::coordinate_bits);
    stopped({.max_coordinate_bits = 15}, StopReason::coordinate_bits);
    std::stop_source source;
    source.request_stop();
    stopped({}, StopReason::cancelled, source.get_token());
}
} // namespace

int main() try {
    rotation();
    rounded();
    curves();
    agreement();
    invalid();
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
