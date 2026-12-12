#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/section.hpp>

#include <algorithm>
#include <stdexcept>

namespace {
using namespace glyphometry;

void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

Outline rectangle(int x, int width) {
    Outline o;
    o.contours = {
        {{{x, 0}, {x + width, 0}}, {{x + width, 0}, {x + width, 4}}, {{x + width, 4}, {x, 4}}, {{x, 4}, {x, 0}}}};
    return o;
}

Section section(const Outline &a, const Outline &b, Point origin, Point direction) {
    auto r = compare_section(a, b, origin, direction);
    require(r.status == SectionStatus::bounded && r.section, "missing bounded section");
    return std::move(*r.section);
}

void lines() {
    auto a = rectangle(0, 6);
    const auto b = rectangle(4, 5);
    const auto s = section(a, b, {0, 2}, {1, 0});
    require(s.uncertainty == 0 && s.bands.size() == 4 && s.runs.size() == 3, "exact partition");
    const int lengths[]{6, 5, 9, 2, 3, 4, 7};
    for (std::size_t i = 0; i < s.lengths.size(); ++i)
        require(s.lengths[i] == MeasureInterval{lengths[i], lengths[i]}, "wrong region length");
    require(section(a, b, {3, 2}, {-1, 0}).lengths == s.lengths, "reversed probe");
    require(section(a, b, {0, 2}, {2, 0}).length(RegionOp::removed).lower == 2, "parameter scale");
    require(section(a, {}, {0, 0}, {1, 1}).length(RegionOp::left).lower == 4, "diagonal through corner");
    const auto vertices = section(a, {}, {0, 0}, {3, 2});
    require(vertices.bands.size() == 2 && vertices.length(RegionOp::left).lower == 2,
            "two opposite corner crossings");
    a.contours.push_back(a.contours.front());
    require(section(a, b, {0, 2}, {1, 0}).lengths == s.lengths, "nonzero multiplicity");
    auto &reverse = a.contours.back();
    std::reverse(reverse.begin(), reverse.end());
    for (auto &edge : reverse)
        std::reverse(edge.begin(), edge.end());
    require(section(a, b, {0, 2}, {1, 0}).length(RegionOp::left).upper == 0, "cancelled contours");
}

void curves() {
    Outline cap;
    cap.contours = {{{{0, 0}, {1, 2}, {2, 0}}, {{2, 0}, {0, 0}}}};
    const Point origin{0, Rational(1, 2)};
    const auto s = section(cap, {}, origin, {1, 0});
    const auto &length = s.length(RegionOp::left);
    require(length.lower > 0 && length.lower * length.lower <= 2 && length.upper * length.upper >= 2 &&
                length.upper - length.lower <= Rational(1, 1024),
            "section of y = x(2-x) must enclose sqrt(2)");
    require(section(cap, {}, {0, 1}, {1, 0}).length(RegionOp::left).upper == 0, "double root");
    const auto [left, right] = split(elevate(cap.contours[0][0]), Rational(2, 7));
    Outline refined;
    refined.contours = {{left, right, cap.contours[0][1]}};
    const auto same = section(cap, refined, origin, {1, 0});
    const auto &diff = same.length(RegionOp::symmetric_difference);
    require(diff.lower == 0 && diff.upper <= Rational(1, 1024), "subdivision and degree invariance");
}

void limits() {
    auto a = rectangle(0, 5);
    const auto test = [&](SectionResult r, SectionStatus expected) {
        require(!r.section && r.status == expected, "partial or incorrectly labelled measurement");
    };
    test(compare_section(a, {}, {}, {}), SectionStatus::invalid_input);
    test(compare_section(a, {}, {}, {1, 0}), SectionStatus::coincident);
    ComparisonLimits limits;
    limits.max_work = 8;
    test(compare_section(a, {}, {0, 1}, {1, 0}, 1, limits), SectionStatus::limit);
    std::stop_source source;
    source.request_stop();
    test(compare_section(a, {}, {0, 1}, {1, 0}, 1, {}, source.get_token()), SectionStatus::cancelled);
    a.units_per_em = 2048;
    test(compare_section(a, {}, {}, {1, 0}), SectionStatus::incompatible_frame);
    a.contours.front().pop_back();
    test(compare_section(a, a, {}, {1, 0}), SectionStatus::invalid_input);
}

void historical(const Font &a, const Font &b) {
    const auto glyph = [](const Font &font, unsigned cp) { return font.outline(font.mappings().at({cp})); };
    const auto left = glyph(a, 0x2592), right = glyph(b, 0x2592);
    const auto result = compare_region(left, right);
    require(result.decision == Decision::proved_different && result.detail.witness.has_value(),
            "medium shade must have a witness within the default budget");
    const auto &q = *result.detail.witness;
    require(winding_at(left, q) == -1 && winding_at(right, q) == 0, "shade winding witness");
    const auto lira = section(glyph(a, 0x20ba), glyph(b, 0x20ba), {400, 0}, {0, 1});
    require(lira.length(RegionOp::added) == MeasureInterval{5, 5} &&
                lira.length(RegionOp::removed) == MeasureInterval{5, 5},
            "lira vertical shift");
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 3)
        return 2;
    lines();
    curves();
    limits();
    historical(Font(argv[1]), Font(argv[2]));
}
