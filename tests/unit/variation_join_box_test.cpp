#include "../fixtures/variable_font.hpp"
#include <glyphometry/editor.h>
#include <glyphometry/variation_join.hpp>

#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace {
using namespace glyphometry;
using fixtures::VariableCase;
using fixtures::variable_data::Bytes;
using Box = std::array<MeasureInterval, 2>;
using Location = std::array<Rational, 2>;

void require(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}

// The stem's upper edge has one intermediate anchor. The mixed tuple
// moves only that anchor vertically. No outer corner sees its peak.
void interior() {
    const auto data = fixtures::variable_font();
    const VariableFont font(data);
    const auto glyph = font.glyph(1);
    const Box square{{{0, 1}, {0, 1}}};
    for (int x : {0, 1})
        for (int y : {0, 1}) {
            const auto corner = variation_join(glyph, Box{{{x, x}, {y, y}}}, 0, 2);
            require(corner.decision == JoinDecision::mergeable && corner.parameter == Rational(1, 2),
                    "a corner lost the midpoint");
        }
    const auto rejected = variation_join(glyph, square, 0, 2);
    require(rejected.decision == JoinDecision::not_subdivision && rejected.vertices == 9 &&
            rejected.witness == std::vector<Rational>(2, Rational(1, 2)) &&
            !rejected.parameter && rejected.reference.empty(), "missed interior peak");

    const Box safe{{{-1, 1}, {-1, 0}}};
    const auto proved = variation_join(glyph, safe, 0, 2);
    require(proved.decision == JoinDecision::mergeable && proved.vertices == 6 &&
            proved.checked == 6 && proved.parameter == Rational(1, 2), "inactive tuple");
    for (int x = -8; x <= 8; ++x)
        for (int y = -8; y <= 0; ++y) {
            const auto outline = glyph.at(Location{Rational(x, 8), Rational(y, 8)});
            const auto &c = outline.contours.at(0);
            const auto &a = c.at(1).front(), &m = c.at(2).front(), &b = c.at(2).back();
            require(a.x + b.x == 2 * m.x && a.y + b.y == 2 * m.y, "midpoint replay");
        }
    const auto composite = font.glyph(2);
    require(variation_join(composite, square, 1, 2).witness == rejected.witness, "nested support");
    require(variation_join(composite, safe, 1, 2).parameter == proved.parameter, "translated child");

    const auto capped = variation_join(glyph, square, 0, 2, 8);
    require(capped.decision == JoinDecision::inconclusive && !capped.parameter &&
            capped.stop_reason == StopReason::work_limit && capped.checked == 0, "vertex budget");
    ComparisonLimits limits;
    limits.max_work = proved.stats.work - 1;
    const auto stopped = variation_join(glyph, safe, 0, 2, 6, limits);
    require(stopped.decision == JoinDecision::inconclusive && !stopped.parameter &&
            stopped.witness.empty() && stopped.reference.empty() &&
            stopped.stop_reason == StopReason::work_limit, "late work stop");
}

// Build an edge split at 1/4. A single negative weight tuple either
// collapses it or moves the split to 1/2 while keeping the edge straight.
Bytes line_font(bool collapse) {
    using namespace fixtures::variable_data;
    auto t = fixtures::variable_tables(VariableCase::standard);
    auto &glyf = t.at("glyf");
    glyf.at(21) = 50;
    glyf.at(23) = 150;
    Bytes tuple;
    words(tuple, {1, 12, 13, 0xa000, -16384, 0});
    // Pin the left end explicitly so IUP cannot shift it.
    tuple.insert(tuple.end(), {3, 2, 1, 1, 1, 0x42});
    words(tuple, {0, collapse ? -50 : 50, collapse ? -200 : 0});
    tuple.insert(tuple.end(), {0x82, 0});
    Bytes gvar;
    const int end = static_cast<int>(tuple.size() / 2);
    words(gvar, {1, 0, 2, 0, 0, 28, 3, 0, 0, 28, 0, 0, end, end});
    gvar.insert(gvar.end(), tuple.begin(), tuple.end());
    t["gvar"] = std::move(gvar);
    return fixtures::variable_data::sfnt(t);
}

void cuts() {
    const Box range{{{-1, 0}, {0, 0}}};
    const auto data = line_font(false);
    const VariableFont font(data);
    const auto glyph = font.glyph(1);
    const auto result = variation_join(glyph, range, 0, 2);
    require(result.decision == JoinDecision::parameter_mismatch && !result.parameter &&
            result.witness.size() == 2 && result.reference.size() == 2, "different local cuts");
    const auto fraction = [&](const std::vector<Rational> &p) -> Rational {
        const auto o = glyph.at(p);
        const auto &c = o.contours.at(0);
        const auto x = c.at(1).front().x;
        return (c.at(2).front().x - x) / (c.at(2).back().x - x);
    };
    require(fraction(result.reference) == Rational(1, 2) &&
            fraction(result.witness) == Rational(1, 4), "witness pair");

    std::unique_ptr<gm_font_t, decltype(&gm_font_free)> handle(gm_font_open_bytes(data.data(), data.size()),
                                                               gm_font_free);
    gm_variation_join_t report{};
    const gm_interval_t box[]{{100, 400}, {100, 100}};
    gm_interval_t witness[2]{}, reference[2]{};
    require(gm_font_check_join(handle.get(), 1, 0, 2, box, 2, 2, nullptr, &report, witness, reference) &&
            report.decision == GM_JOIN_PARAMETER_MISMATCH &&
            reference[0].lower == 100 && reference[0].upper == 100 &&
            witness[0].lower == 400 && witness[0].upper == 400, "user-space cut pair");

    const auto collapsed = VariableFont(line_font(true)).glyph(1);
    const auto common = variation_join(collapsed, range, 0, 2);
    require(common.decision == JoinDecision::mergeable && common.parameter == Rational(1, 4),
            "constant vertex must not impose a cut");
    const auto point = variation_join(collapsed, Box{{{-1, -1}, {0, 0}}}, 0, 2);
    require(point.decision == JoinDecision::mergeable && point.parameter == Rational(1, 2),
            "all-constant convention");
}

// The peak occupies a plateau from weight 700 through 850. Report only
// the part the user selected. The width still has a unique inverse.
void flat_map() {
    auto t = fixtures::variable_tables(VariableCase::standard);
    auto &avar = t.at("avar");
    avar.resize(8);
    fixtures::variable_data::words(avar, {5, -16384, -16384, 0, 0, 8192, 8192,
                                         12288, 8192, 16384, 16384,
                                         3, -16384, -16384, 0, 0, 16384, 16384});
    const auto bytes = fixtures::variable_data::sfnt(t);
    std::unique_ptr<gm_font_t, decltype(&gm_font_free)> font(gm_font_open_bytes(bytes.data(), bytes.size()),
                                                            gm_font_free);
    const gm_interval_t box[]{{730, 810}, {100, 125}};
    gm_variation_join_t report{};
    gm_interval_t witness[2]{};
    require(gm_font_check_join(font.get(), 1, 0, 2, box, 2, 3, nullptr, &report, witness, nullptr) &&
            report.decision == GM_JOIN_NOT_SUBDIVISION && report.vertices == 3 &&
            witness[0].lower == 730 && witness[0].upper == 810 &&
            witness[1].lower == 112.5 && witness[1].upper == 112.5, "clipped avar preimage");
}

void jumps() {
    const auto glyph = VariableFont(fixtures::variable_font(VariableCase::one_sided)).glyph(1);
    const Box active{{{0, 1}, {0, 1}}};
    try {
        (void)variation_join(glyph, active, 0, 2);
        throw std::runtime_error("accepted a discontinuity");
    } catch (const Unsupported &) {
    }
    const Box inactive{{{0, 1}, {0, 0}}};
    require(variation_join(glyph, inactive, 0, 2).parameter == Rational(1, 2), "inactive jump");
}
} // namespace

int main() try {
    interior();
    cuts();
    flat_map();
    jumps();
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
