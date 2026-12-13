#include "../fixtures/variable_font.hpp"
#include <glyphometry/unsubdivide.hpp>
#include <glyphometry/variation_join.hpp>

#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <algorithm>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace glyphometry;

void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

template <class Exception, class Operation>
void reject(const Operation &operation, const char *message) {
    try {
        operation();
    } catch (const Exception &) {
        return;
    }
    throw std::runtime_error(message);
}

void require_stopped(const VariationJoin &result, StopReason reason, const char *message) {
    require(result.decision == JoinDecision::inconclusive && result.stop_reason == reason &&
                !result.parameter.has_value() && result.witness.empty() && result.reference.empty() &&
                result.vertices == 0 && result.checked == 0,
            message);
}

using fixtures::variable_data::Bytes;
using fixtures::variable_data::words;

struct GlyfPoint {
    std::int16_t x{}, y{};
    bool on{true};
};

struct AxisSupport {
    std::int16_t start{}, peak{}, end{};
};

struct TupleSpec {
    std::array<AxisSupport, 2> support{};
    std::vector<std::pair<std::int16_t, std::int16_t>> deltas;
};

struct GlyphSpec {
    std::vector<GlyfPoint> points;
    std::vector<TupleSpec> tuples;
};

// The standard two-axis fixture supplies the SFNT tables. Replace its
// contours and tuple data with small exactly subdivided test curves.
void append_glyph(Bytes &glyf, const std::vector<GlyfPoint> &p) {
    if (p.empty())
        return;
    const auto [xmin, xmax] = std::ranges::minmax_element(p, {}, &GlyfPoint::x);
    const auto [ymin, ymax] = std::ranges::minmax_element(p, {}, &GlyfPoint::y);
    words(glyf, {1, xmin->x, ymin->y, xmax->x, ymax->y, static_cast<int>(p.size() - 1), 0});
    for (const auto &v : p)
        glyf.push_back(v.on);
    for (auto axis : {&GlyfPoint::x, &GlyfPoint::y}) {
        int prev = 0;
        for (const auto &v : p) {
            words(glyf, {v.*axis - prev});
            prev = v.*axis;
        }
    }
    if (glyf.size() % 2)
        glyf.push_back(0);
}

void append_tuples(Bytes &data, const GlyphSpec &glyph) {
    if (glyph.tuples.empty())
        return;
    const auto n = static_cast<int>(glyph.points.size() + 4);
    const auto count = static_cast<int>(glyph.tuples.size());
    require(n <= 64, "expected one packed delta run");
    words(data, {0x8000 | count, 4 + 16 * count});
    for (const auto &tuple : glyph.tuples) {
        const auto &[x, y] = tuple.support;
        words(data, {2 * (1 + 2 * n), 0xc000, x.peak, y.peak, x.start, y.start, x.end, y.end});
    }
    data.push_back(0); // Shared dense points, including the four phantoms.
    for (const auto &tuple : glyph.tuples) {
        require(tuple.deltas.size() == glyph.points.size(), "fixture delta count");
        for (bool vertical : {false, true}) {
            data.push_back(static_cast<std::uint8_t>(0x40 | (n - 1)));
            for (const auto &[x, y] : tuple.deltas)
                words(data, {vertical ? y : x});
            words(data, {0, 0, 0, 0});
        }
    }
    if (data.size() % 2)
        data.push_back(0);
}

VariableFont build_synthetic_font(const std::vector<GlyphSpec> &glyphs) {
    const int count = static_cast<int>(glyphs.size());
    auto t = fixtures::variable_tables(fixtures::VariableCase::standard);
    t.erase("avar");
    t["maxp"].at(5) = static_cast<std::uint8_t>(count);
    t["hhea"].at(35) = static_cast<std::uint8_t>(count);
    Bytes hmtx, glyf, loca, gvar, data, fvar;
    words(fvar, {1, 0, 16, 2, 2, 20, 0, 12,
                 0x7767, 0x6874, -1, 0, 0, 0, 1, 0, 0, 256,
                 0x7764, 0x7468, 0, 0, 0, 0, 1, 0, 0, 257});
    words(gvar, {1, 0, 2, 0, 0, 0, count, 0, 0, 20 + 2 * (count + 1), 0});
    words(loca, {0, 0});
    for (const auto &glyph : glyphs) {
        words(hmtx, {500, 0});
        append_glyph(glyf, glyph.points);
        words(loca, {0, static_cast<int>(glyf.size())});
        append_tuples(data, glyph);
        words(gvar, {static_cast<int>(data.size() / 2)});
    }
    gvar.insert(gvar.end(), data.begin(), data.end());
    t["fvar"] = std::move(fvar);
    t["hmtx"] = std::move(hmtx);
    t["glyf"] = std::move(glyf);
    t["loca"] = std::move(loca);
    t["gvar"] = std::move(gvar);
    return VariableFont(fixtures::variable_data::sfnt(t));
}

void raleway(const std::filesystem::path &path) {
    const VariableFont font(path);
    const auto glyph = font.glyph(555);
    require(glyph.axis_count() == 1, "expected single-axis Raleway.ttf");

    const Rational half(1, 2);
    const Rational knot(3277, 8192);

    const std::array at_zero{MeasureInterval{0, 0}};
    for (const int endpoint : {0, 1}) {
        const auto one = variation_join(glyph, std::array{MeasureInterval{endpoint, endpoint}}, 0, 1);
        require(one.decision == JoinDecision::mergeable && one.parameter == half &&
                one.vertices == 1 && one.checked == 1 && one.witness.empty() &&
                one.reference.empty() && one.stop_reason == StopReason::none, "Raleway endpoint");
    }
    const std::array endpoints{glyph.at(std::array{Rational(0)}), glyph.at(std::array{Rational(1)})};
    require(unsubdivide(endpoints, 0, 1).parameter == half, "unsubdivide on Raleway endpoints");

    const std::array full_box{MeasureInterval{0, 1}};
    const auto full = variation_join(glyph, full_box, 0, 1);
    require(full.stop_reason == StopReason::none && !full.parameter && full.reference.empty() &&
            full.decision == JoinDecision::not_subdivision && full.witness == std::vector<Rational>{knot} &&
            full.vertices == 3 && full.checked == 2, "Raleway interior rejection");
    const auto middle = variation_join(glyph, std::array{MeasureInterval{knot, knot}}, 0, 1);
    require(middle.decision == JoinDecision::not_subdivision, "Raleway witness replay");

    // Cancellation.
    std::stop_source stop;
    stop.request_stop();
    require_stopped(variation_join(glyph, full_box, 0, 1, 4096, {}, stop.get_token()),
                    StopReason::cancelled, "cancellation should stop cleanly");

    // Vertex cap and work cap (no partial proof on any stop).
    require_stopped(variation_join(glyph, at_zero, 0, 1, 0), StopReason::work_limit,
                    "zero vertex cap should stop with work_limit");
    require(variation_join(glyph, at_zero, 0, 1, 1).decision == JoinDecision::mergeable,
            "vertex cap should be inclusive");
    require_stopped(variation_join(glyph, full_box, 0, 1, 2), StopReason::work_limit,
                    "vertex cap below grid count should stop with work_limit");
    require_stopped(variation_join(glyph, full_box, 0, 1, 4096, {.max_work = full.stats.work - 1}),
                    StopReason::work_limit, "work limit should stop without partial proof");
    require_stopped(variation_join(glyph, at_zero, 0, 1, 4096, {.max_intermediate_bits = 1}),
                    StopReason::intermediate_bits, "intermediate bit limit should stop");
    require_stopped(variation_join(glyph, std::array{MeasureInterval{Rational(1, 1024), Rational(1, 1024)}},
                                   0, 1, 4096, {.max_coordinate_bits = 4}),
                    StopReason::coordinate_bits, "coordinate bit limit should stop");

    // Invalid contour / seam selectors.
    const auto base = glyph.at(std::array{Rational(0)});
    const auto contour_count = base.contours.size();
    const auto seam_count = base.contours.at(0).size();
    require_stopped(variation_join(glyph, at_zero, 0, seam_count), StopReason::invalid_outline,
                    "out-of-range seam should be rejected");
    require_stopped(variation_join(glyph, at_zero, 0, std::numeric_limits<std::size_t>::max()),
                    StopReason::invalid_outline, "max size_t seam should be rejected");
    require_stopped(variation_join(glyph, at_zero, contour_count, 0), StopReason::invalid_outline,
                    "out-of-range contour should be rejected");

    // Partition contract errors (dimensions, reversed interval, out of range).
    reject<std::invalid_argument>([&] { (void)variation_join(glyph, {}, 0, 1); }, "empty box rejected");
    reject<std::invalid_argument>(
        [&] { (void)variation_join(glyph, std::array{MeasureInterval{0, 1}, MeasureInterval{0, 1}}, 0, 1); },
        "extra box dimension rejected");
    reject<std::invalid_argument>(
        [&] { (void)variation_join(glyph, std::array{MeasureInterval{1, 0}}, 0, 1); },
        "reversed box interval rejected");
    reject<std::invalid_argument>(
        [&] { (void)variation_join(glyph, std::array{MeasureInterval{0, 2}}, 0, 1); },
        "out-of-domain box rejected");
}

void synthetic() {
    // Parent P0 = {(0,0), (90,180), (270,0)} split at 1/3 -> {(0,0),(30,60),(70,80)} & {(70,80),(150,120),(270,0)}.
    const std::vector<GlyfPoint> quad_split{
        {0, 0, true}, {30, 60, false}, {70, 80, true}, {150, 120, false}, {270, 0, true}};
    const TupleSpec linear_delta{
        {AxisSupport{0, 16384, 16384}, AxisSupport{}},
        {{0, 0}, {30, 30}, {60, 40}, {120, 60}, {180, 0}}};
    const TupleSpec tent_mergeable{
        {AxisSupport{0, 8192, 16384}, AxisSupport{0, 8192, 16384}},
        {{0, 0}, {0, 30}, {10, 50}, {30, 90}, {90, 90}}};
    const TupleSpec tent_broken{
        {AxisSupport{0, 8192, 16384}, AxisSupport{0, 8192, 16384}},
        {{0, 0}, {0, 0}, {0, 10}, {0, 0}, {0, 0}}};

    // Rotated version of quad_split + linear_delta placing the mergeable seam at cyclic seam 0.
    const std::vector<GlyfPoint> cyclic_pts{
        {70, 80, true}, {150, 120, false}, {270, 0, true}, {0, 0, true}, {30, 60, false}};
    const TupleSpec cyclic_delta{
        {AxisSupport{0, 16384, 16384}, AxisSupport{}},
        {{60, 40}, {120, 60}, {180, 0}, {0, 0}, {30, 30}}};

    const VariableFont font = build_synthetic_font({
        // gid 0: empty glyph
        {{}, {}},
        // gid 1: 2D mergeable quadratic subdivision (t = 1/3) with 2D interior tent
        {quad_split, {linear_delta, tent_mergeable}},
        // gid 2: 2D not_subdivision at interior tent (1/2, 1/2)
        {quad_split, {linear_delta, tent_broken}},
        // gid 3: parameter_mismatch (t = 1/3 at x=0, t = 1/2 at x=1)
        {{{0, 0, true}, {40, 0, true}, {120, 0, true}},
         {{{AxisSupport{0, 16384, 16384}, AxisSupport{}}, {{0, 0}, {20, 0}, {0, 0}}}}},
        // gid 4: cyclic seam 0 mergeable (t = 1/3)
        {cyclic_pts, {cyclic_delta}},
        // gid 5: mixed line + quadratic (elevated line) mergeable (t = 1/3)
        {{{0, 0, true}, {40, 0, true}, {80, 0, false}, {120, 0, true}},
         {{{AxisSupport{0, 16384, 16384}, AxisSupport{}}, {{0, 0}, {0, 20}, {0, 40}, {0, 60}}}}},
        // gid 6: all-constant pieces across the box (must return 1/2)
        {{{10, 20, true}, {10, 20, true}, {10, 20, true}},
         {{{AxisSupport{0, 16384, 16384}, AxisSupport{}}, {{5, -3}, {5, -3}, {5, -3}}}}},
        // gid 7: constant at x=0, non-constant t=1/3 at x=1 (constant admits shared cut 1/3)
        {{{0, 0, true}, {0, 0, true}, {0, 0, true}},
         {{{AxisSupport{0, 16384, 16384}, AxisSupport{}}, {{0, 0}, {40, 0}, {120, 0}}}}},
        // gid 8: one constant piece + one non-constant piece (not_subdivision)
        {{{0, 0, true}, {0, 0, true}, {60, 0, true}}, {}},
        // gid 9: one-sided discontinuity at x = 1/2
        {{{0, 0, true}, {40, 0, true}, {120, 0, true}},
         {{{AxisSupport{0, 8192, 8192}, AxisSupport{}}, {{0, 0}, {0, 50}, {0, 0}}}}},
        // gid 10: single-segment contour (invalid selector)
        {{{0, 0, false}}, {}},
    });

    const Rational third(1, 3), half(1, 2);
    const std::array unit2d{MeasureInterval{0, 1}, MeasureInterval{0, 1}};
    const std::array line_x{MeasureInterval{0, 1}, MeasureInterval{0, 0}};
    const std::array origin{MeasureInterval{0, 0}, MeasureInterval{0, 0}};

    // gid 0: empty glyph -> invalid_outline
    require_stopped(variation_join(font.glyph(0), origin, 0, 0), StopReason::invalid_outline,
                    "empty glyph should reject selector");

    // gid 1: 2D mergeable with 9 grid vertices
    {
        const auto g = font.glyph(1);
        const auto res = variation_join(g, unit2d, 0, 1);
        require(res.decision == JoinDecision::mergeable && res.parameter == third &&
                    res.vertices == 9 && res.checked == 9 && res.witness.empty() &&
                    res.reference.empty() && res.stop_reason == StopReason::none,
                "2D mergeable quadratic subdivision");
        // Verify interior non-knot point merges at the certified parameter.
        const auto interior = g.at(std::array{Rational(1, 4), Rational(3, 4)});
        require(unsubdivide(std::array{interior}, 0, 1).parameter == third,
                "interior cell point must satisfy certified cut");
        require_stopped(variation_join(g, unit2d, 0, 1, 8), StopReason::work_limit,
                        "2D vertex cap exceeded");
        require(variation_join(g, unit2d, 0, 1, 9).decision == JoinDecision::mergeable,
                "2D vertex cap inclusive");
        // Out-of-domain on one-sided wdth axis and reversed interval.
        reject<std::invalid_argument>(
            [&] { (void)variation_join(g, std::array{MeasureInterval{0, 0}, MeasureInterval{-1, 0}}, 0, 1); },
            "out-of-domain negative wdth rejected");
        reject<std::invalid_argument>(
            [&] { (void)variation_join(g, std::array{MeasureInterval{1, 0}, MeasureInterval{0, 1}}, 0, 1); },
            "reversed 2D box rejected");
        reject<std::invalid_argument>(
            [&] { (void)variation_join(g, std::array{MeasureInterval{0, 1}}, 0, 1); },
            "wrong 2D box dimension rejected");
    }

    // gid 2: 2D corners mergeable, interior tent fails with exact witness (1/2, 1/2)
    {
        const auto g = font.glyph(2);
        for (int i : {0, 1})
            for (int j : {0, 1}) {
                const auto corner = variation_join(g, std::array{MeasureInterval{i, i}, MeasureInterval{j, j}}, 0, 1);
                require(corner.decision == JoinDecision::mergeable && corner.parameter == third,
                        "gid 2 corners should individually merge at 1/3");
            }
        const auto res = variation_join(g, unit2d, 0, 1);
        require(res.decision == JoinDecision::not_subdivision && !res.parameter.has_value() &&
                    res.witness == std::vector<Rational>{half, half} && res.reference.empty() &&
                    res.vertices == 9 && res.checked == 5 && res.stop_reason == StopReason::none,
                "2D interior tent must report exact witness");
    }

    // gid 3: parameter_mismatch with both exact witness and reference
    {
        const auto res = variation_join(font.glyph(3), line_x, 0, 1);
        require(res.decision == JoinDecision::parameter_mismatch && !res.parameter.has_value() &&
                    res.reference == std::vector<Rational>{0, 0} &&
                    res.witness == std::vector<Rational>{1, 0} &&
                    res.vertices == 2 && res.checked == 2 && res.stop_reason == StopReason::none,
                "parameter_mismatch must report both witness and reference");
    }

    const auto check_cut = [&](GlyphId gid, std::size_t seam, const Rational &expected, const char *label) {
        const auto res = variation_join(font.glyph(gid), line_x, 0, seam);
        require(res.decision == JoinDecision::mergeable && res.parameter == expected &&
                res.vertices == 2 && res.checked == 2 && res.stop_reason == StopReason::none, label);
    };
    check_cut(4, 0, third, "cyclic seam");
    check_cut(5, 1, third, "mixed degree");
    check_cut(6, 1, half, "all constant");
    check_cut(7, 1, third, "constant then nonconstant");

    // gid 8: constant + non-constant piece at same vertex -> not_subdivision
    {
        const auto res = variation_join(font.glyph(8), origin, 0, 1);
        require(res.decision == JoinDecision::not_subdivision &&
                    res.witness == std::vector<Rational>{0, 0} && res.reference.empty(),
                "half-constant seam must fail as not_subdivision");
    }

    // gid 9: active one-sided jump throws Unsupported; closed continuous side works
    {
        const auto g = font.glyph(9);
        reject<Unsupported>([&] { (void)variation_join(g, line_x, 0, 1); },
                            "active one-sided jump must throw Unsupported");
        const auto continuous_side =
            variation_join(g, std::array{MeasureInterval{0, half}, MeasureInterval{0, 0}}, 0, 1);
        require(continuous_side.decision == JoinDecision::not_subdivision &&
                    continuous_side.witness == std::vector<Rational>{half, 0},
                "continuous side of one-sided tuple should evaluate cleanly");
    }

    // gid 10: 1-segment contour -> invalid_outline
    require_stopped(variation_join(font.glyph(10), origin, 0, 0), StopReason::invalid_outline,
                    "single-segment contour should reject seam");
}

} // namespace

int main(int argc, char **argv) {
    try {
        if (argc != 2)
            throw std::runtime_error("Usage: variation_join_test <path-to-Raleway.ttf>");
        raleway(argv[1]);
        synthetic();
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
