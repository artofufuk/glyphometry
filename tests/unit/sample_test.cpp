#include "../fixtures/variable_font.hpp"
#include <glyphometry/deviation.hpp>

#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using fixtures::variable_data::Bytes;
using fixtures::variable_data::words;
using Mode = OutlinePrecision;
constexpr OutlineSampling fixed{Mode::fixed_26_6};
constexpr OutlineSampling floating_mode{Mode::binary32};
using Relation = DeviationRelation;
using Location = std::array<Rational, 2>;

void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

template <class F> void invalid(F operation) {
    try {
        operation();
    } catch (const std::invalid_argument &) {
        return;
    }
    throw std::runtime_error("expected invalid argument");
}

DeviationOptions weight() {
    DeviationOptions options;
    options.ranges = {{0, 0, 1}};
    options.threshold = 1;
    return options;
}

// The stem translates as a unit. The pair places two copies of the stem.
// These fixtures retain the relevant variation data without the source
// glyphs, so the precision regressions run offline with only the core.
VariableFont fixture(const Bytes &stem, const Bytes &pair = {}) {
    auto tables = fixtures::variable_tables(fixtures::VariableCase::standard);
    auto &table = tables["gvar"];
    table.clear();
    const auto n = static_cast<int>(stem.size());
    const auto m = static_cast<int>(pair.size());
    check(n % 2 == 0 && m % 2 == 0, "unaligned fixture");
    words(table, {1, 0, 2, 0, 0, 0, 3, 0, 0, 28, 0, 0, n / 2, (n + m) / 2});
    table.insert(table.end(), stem.begin(), stem.end());
    table.insert(table.end(), pair.begin(), pair.end());
    return VariableFont(fixtures::variable_data::sfnt(tables));
}

void simple(int slope, int tent, const Rational &expected) {
    // Roboto, normalized width -1. Both the endpoint ramp and the
    // interior tent must contribute before rounding the stored point.
    Bytes stem;
    words(stem, {2, 28, 7, 0xa000, 16384, 0, 7, 0xe000, 11368, 0, 0, 0, 16384, 0});
    for (int d : {slope, tent})
        stem.insert(stem.end(), {1, 0, 0, 0, static_cast<std::uint8_t>(d), 0, 0});
    const auto font = fixture(stem);
    for (auto id : {1, 2}) {
        const auto glyph = font.glyph(id);
        const auto original = interpolation_deviation(glyph, weight()).report.value();
        const auto rounded = sampled_deviation(glyph, weight(), fixed).report.value();
        const auto floating = sampled_deviation(glyph, weight(), floating_mode).report.value();
        check(original.relation == Relation::equal && floating.relation == Relation::equal, "lost equality");
        const Rational square = expected * expected;
        check(rounded.relation == Relation::above && rounded.peak_squared == MeasureInterval{square, square} &&
                  rounded.location->normalized[0] == Rational(1421, 2048), "missed fixed-point crossing");
        check(interpolation_deviation(glyph, weight()).report->peak_squared == original.peak_squared,
              "sampling modified the exact program");
    }
}

void composite() {
    // Source Sans 3 gid 653. At the middle knot the child moves by
    // (16,-38). The placement delta is (98,22) times the normalized weight.
    Bytes stem, pair;
    words(stem, {2, 36, 7, 0xe000, 9830, 0, 0, 0, 16384, 0,
                 7, 0xe000, 16384, 0, 9830, 0, 16384, 0});
    stem.insert(stem.end(), {1, 0, 0, 0, 16, 0, 218, 1, 0, 0, 0, 26, 0, 194});
    words(pair, {1, 12, 10, 0xa000, 16384, 0});
    pair.insert(pair.end(), {2, 1, 0, 1, 1, 98, 98, 1, 22, 22});
    const auto glyph = fixture(stem, pair).glyph(2);
    const auto original = interpolation_deviation(glyph, weight()).report.value();
    const auto rounded = sampled_deviation(glyph, weight(), fixed).report.value();
    const auto floating = sampled_deviation(glyph, weight(), floating_mode).report.value();
    check(original.relation == Relation::below && original.peak_squared.lower == Rational(6735485, 8388608) &&
              original.peak_squared == floating.peak_squared, "incorrect rational component delta");
    check(rounded.relation == Relation::above && rounded.peak_squared.lower == Rational(5727725, 4194304) &&
              rounded.peak_squared.lower == rounded.peak_squared.upper, "fractional component placement");
    const auto position = glyph.sample(Location{Rational(4915, 8192), 0}, fixed);
    check(position.contours.at(1).at(0).front() == Point{615, -25}, "round placement before translation");
}

void binary_accumulation() {
    // At x=40 a binary32 step is 2^-18. One sparse displacement
    // followed by a dense one adds up to a full step before translation.
    Bytes stem;
    words(stem, {2, 20, 6, 0xa000, 16384, 0, 5, 0xa000, 16384, 0});
    stem.insert(stem.end(), {1, 0, 0, 0, 1, 0x80, 0, 0, 1, 0x87, 0x88, 0});
    const auto glyph = fixture(stem).glyph(1);
    const Location tiny{Rational(1, 524288), 0};
    const auto sample = glyph.sample(tiny, floating_mode);
    check(sample.contours.at(0).front().front().x == 40 + Rational(1, 262144), "lost buffered half steps");

    // Shared dense tuples update the encoded component position in
    // sequence. Each half step at x=500 rounds to the even position.
    Bytes pair;
    words(pair, {0x8003, 28, 5, 0x8000, 16384, 0, 5, 0x8000, 16384, 0, 5, 0x8000, 16384, 0});
    pair.push_back(0);
    for (int i = 0; i < 3; ++i)
        pair.insert(pair.end(), {1, 0, 1, 0x83, 0x85});
    const auto composite = fixture({}, pair).glyph(2);
    const Location position{Rational(1, 65536), 0};
    const auto original = composite.at(position);
    const auto rounded = composite.sample(position, floating_mode);
    check(original.contours.at(1).front().front().x == 540 + Rational(3, 65536) &&
          rounded.contours.at(1).front().front().x == 540, "component accumulation frame");
}

void midpoints() {
    const auto glyph = VariableFont(fixtures::variable_font(fixtures::VariableCase::implied)).glyph(1);
    const auto x = [](const Outline &o) { return o.contours.at(0).at(0).back().x; };
    // The second control rounds to 140, so the fixed midpoint is 90.
    const Location tiny{Rational(1, 16384), 0};
    check(x(glyph.at(tiny)) == 90 + Rational(25, 16384), "exact midpoint");
    check(x(glyph.sample(tiny, fixed)) == 90, "pre-variation midpoint");
    const Location half_step{Rational(1, 4096), 0};
    check(x(glyph.sample(half_step, fixed)) == 90 + Rational(1, 128),
          "implied midpoint snapped to stored grid");
    // The negative weight shifts the horizontal origin by 3/262144.
    // The two controls retain different fractions in binary32.
    const Location fine{Rational(-1, 1048576), 0};
    const auto drawing = glyph.sample(fine, floating_mode);
    const auto &c = drawing.contours.at(0);
    check(c[0].back() == c[1].front(), "binary32 contour disconnected");
    check(c[0][1].x == 40 + Rational(3, 262144) && c[1][1].x == 140 + Rational(1, 65536),
          "wrong control precision");
    check(x(drawing) == 90 + Rational(1, 65536) && x(drawing) != (c[0][1].x + c[1][1].x) / 2,
          "implied point was not emitted in binary32");
}

void transformed_grid() {
    const auto pair = VariableFont(fixtures::variable_font(fixtures::VariableCase::scaled)).glyph(2);
    const Location pos{Rational(1, 8192), 0};
    const auto x = [&](unsigned scale) {
        const auto outline = pair.sample(pos, {Mode::fixed_26_6, scale});
        return outline.contours.at(1).at(3).front().x;
    };
    // The stored point lands at 240 + 1/64 before the one-half transform.
    // Only the transformed coordinate gains precision with ppem.
    check(x(1) == 370 + Rational(1, 64), "transformed half step");
    check(x(2) == 370 + Rational(1, 128) && x(16) == x(2), "scaled transform grid");
    invalid([&] { (void)x(0); });
    invalid([&] { (void)x(66); });
    invalid([&] { (void)pair.sample(pos, {Mode::binary32, 2}); });
}

void sampling_contract() {
    const auto glyph = VariableFont(fixtures::variable_font()).glyph(1);
    auto options = weight();
    const auto mode = fixed;
    const auto ends = sampled_deviation(glyph, options, mode).report.value();
    check(ends.vertices == 2 && !ends.location, "unexpected interior sample");
    const std::array nodes{AxisSample{0, Rational(1, 16384)}, AxisSample{0, 0}, AxisSample{0, Rational(1, 16384)}};
    const auto sampled = sampled_deviation(glyph, options, mode, nodes).report.value();
    check(sampled.vertices == 3 && sampled.peak_squared.lower == Rational(625, 16777216),
          "missed interior rounding on a linear span");
    check(!interpolation_deviation(glyph, options).report->location, "continuous span changed");
    for (auto bad : {AxisSample{0, -1}, AxisSample{1, 0}, AxisSample{42, 0}})
        invalid([&] { (void)sampled_deviation(glyph, options, mode, std::array{bad}); });
    invalid([&] { (void)sampled_deviation(glyph, options, {Mode::exact}); });
    invalid([&] { (void)glyph.sample(Location{}, {static_cast<Mode>(99)}); });
    options.max_vertices = 2;
    const auto capped = sampled_deviation(glyph, options, mode, nodes);
    check(!capped.report && capped.stop_reason == StopReason::work_limit, "vertex cap");
    std::stop_source stop;
    stop.request_stop();
    const auto cancelled = sampled_deviation(glyph, options, mode, nodes, {}, stop.get_token());
    check(!cancelled.report && cancelled.stop_reason == StopReason::cancelled, "cancellation");
}
} // namespace

int main() {
    try {
        simple(-49, -1, Rational(2051, 2048));
        simple(-6, 1, Rational(1031, 1024));
        composite();
        binary_accumulation();
        midpoints();
        transformed_grid();
        sampling_contract();
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
