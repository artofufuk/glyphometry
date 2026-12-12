#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/ink.hpp>
#ifdef GLYPHOMETRY_TEST_VERIFY
#include <glyphometry/ink_verifier.hpp>
#endif

#include <algorithm>
#include <stdexcept>
#include <thread>

namespace {
using namespace glyphometry;
using Op = RegionOp;

void check(bool condition, const char *msg) {
    if (!condition)
        throw std::runtime_error(msg);
}

Contour box(int x, int y, int r, int t) {
    return {{{x, y}, {r, y}}, {{r, y}, {r, t}}, {{r, t}, {x, t}}, {{x, t}, {x, y}}};
}

Contour reverse(Contour contour) {
    std::reverse(contour.begin(), contour.end());
    for (auto &s : contour)
        std::reverse(s.begin(), s.end());
    return contour;
}

Outline outline(Contour c) {
    Outline o;
    o.contours.push_back(std::move(c));
    return o;
}

Outline parabola() {
    return outline({{{0, 0}, {1, 2}, {2, 0}}, {{2, 0}, {0, 0}}});
}

InkCertificate measure(const Outline &a, const Outline &b, const InkOptions &options = {}) {
    auto result = compare_ink(a, b, options);
    check(result.status == InkStatus::bounded && result.certificate && result.target_met, "missing ink bounds");
    auto &p = *result.certificate;
    for (auto op : {Op::left, Op::right, Op::set_union, Op::intersection, Op::added, Op::removed,
                    Op::symmetric_difference}) {
        const auto v = p.area(op);
        check(v.lower >= 0 && v.lower <= v.upper && v.upper - v.lower <= options.max_area_width,
              "invalid area bounds");
    }
    for (const auto &m : {p.iou(), p.dice()})
        check(m.lower >= 0 && m.lower <= m.upper && m.upper <= 1, "invalid similarity bounds");
#ifdef GLYPHOMETRY_TEST_VERIFY
    check(verification::verify_ink_json(a, b, encode_ink(p), options.window).accepted, "ink replay");
#endif
    return std::move(p);
}

void exact(const InkCertificate &p, Op op, const Rational &q) {
    const auto m = p.area(op);
    if (m != MeasureInterval{q, q})
        throw std::runtime_error("expected " + q.str() + " got [" + m.lower.str() + "," + m.upper.str() +
                                 "] for region " + std::to_string(static_cast<int>(op)));
}

void polygons() {
    const auto empty = measure({}, {});
    check(empty.iou() == MeasureInterval{1, 1} && empty.dice() == MeasureInterval{1, 1}, "empty convention");
    const auto a = outline(box(0, 0, 6, 4)), b = outline(box(4, 0, 9, 4));
    const auto p = measure(a, b);
    const int answers[]{24, 20, 36, 8, 12, 16, 28};
    for (unsigned i = 0; i < 7; ++i)
        exact(p, static_cast<Op>(i), answers[i]);
    check(p.iou() == MeasureInterval{Rational(2, 9), Rational(2, 9)} && p.dice().lower == Rational(4, 11),
          "scores");
    check(p.min_iou(Rational(2, 9)) == InkDecision::pass && p.min_iou(Rational(223, 1000)) == InkDecision::fail,
          "inclusive threshold");
    const auto local = measure(a, b, {InkWindow{3, 1, 7, 3}});
    exact(local, Op::added, 2);
    exact(local, Op::removed, 2);
    exact(local, Op::intersection, 4);
    exact(measure(a, outline(box(6, 0, 10, 4))), Op::intersection, 0);
    exact(measure(a, outline(box(6, 4, 7, 6))), Op::set_union, 26);
    exact(measure(a, {}, {InkWindow{-1, -1, 0, 4}}), Op::left, 0);
    exact(measure(a, rescale_upem(a, 2048)), Op::symmetric_difference, 0);

    auto ring = outline(box(0, 0, 8, 8));
    ring.contours.push_back(reverse(box(2, 2, 6, 6)));
    exact(measure(ring, {}), Op::left, 48);
    ring.contours.push_back(box(0, 0, 8, 8));
    exact(measure(ring, {}), Op::left, 64);
    ring.contours.push_back(reverse(box(0, 0, 8, 8)));
    exact(measure(ring, {}), Op::left, 48);

    // A self-crossing polygon with signed area zero has two filled faces.
    auto bow = outline({{{0, 0}, {4, 4}}, {{4, 4}, {0, 4}}, {{0, 4}, {4, 0}}, {{4, 0}, {0, 0}}});
    exact(measure(bow, {}), Op::left, 8);
    exact(measure(bow, outline(box(0, 0, 4, 2))), Op::intersection, 4);
    const auto crossed = measure(bow, {}, {InkWindow{1, 1, 3, 3}});
    exact(crossed, Op::left, 2);
    bow.contours.push_back(reverse(bow.contours.front()));
    exact(measure(bow, {}), Op::left, 0);

    // Collinear control points may run backwards past both endpoints.
    auto backtrack = a;
    backtrack.contours.front().front() = {{0, 0}, {20, 0}, {-12, 0}, {6, 0}};
    exact(measure(backtrack, a), Op::symmetric_difference, 0);
}

void curves() {
    const auto a = parabola();
    const Rational area(4, 3);
    const auto cap = measure(a, {});
    exact(cap, Op::left, area);
    check(cap.depths.size() == 2, "isolated lens should not split");
    auto raised = a;
    raised.contours[0][0] = elevate(raised.contours[0][0]);
    exact(measure(a, raised), Op::intersection, area);
    auto flipped = outline(reverse(raised.contours.front()));
    exact(measure(a, flipped), Op::symmetric_difference, 0);
    auto doubled = a;
    doubled.contours.push_back(a.contours.front());
    exact(measure(doubled, a), Op::intersection, area);
    doubled.contours[1] = reverse(doubled.contours[1]);
    exact(measure(doubled, a), Op::added, area);

    auto [l, r] = split(a.contours.front().front(), Rational(1, 2));
    const auto halves = outline({l, r, a.contours.front().back()});
    exact(measure(a, halves), Op::symmetric_difference, 0);
    const auto [first, second] = split(raised.contours.front().front(), Rational(2, 7));
    const auto uneven = outline({first, second, a.contours.front().back()});
    const auto difference = measure(a, uneven).area(Op::symmetric_difference);
    check(difference.lower == 0 && difference.upper <= Rational(1, 1024), "unequal parameter intervals");
    exact(measure(a, {}, {InkWindow{0, 0, 1, 2}}), Op::left, Rational(2, 3));
    exact(measure(a, {}, {InkWindow{0, 1, 2, 2}}), Op::left, 0);

    // Area under y=1-(x-1)^2 above y=1/2 equals sqrt(2)/3.
    const InkOptions window{InkWindow{0, Rational(1, 2), 2, 2}, Rational(1, 1'000'000'000)};
    const auto clipped = measure(a, {}, window);
    const auto bounds = clipped.area(Op::left);
    exact(clipped, Op::intersection, 0);
    check(clipped.iou() == MeasureInterval{}, "empty right score");
    check(9 * bounds.lower * bounds.lower <= 2 && 9 * bounds.upper * bounds.upper >= 2 && bounds.lower > 0,
          "irrational clipped parabola");
    const auto cubic = outline({{{0, 0}, {0, 3}, {3, 3}, {3, 0}}, {{3, 0}, {0, 0}}});
    exact(measure(cubic, {}), Op::left, Rational(27, 5));
    const auto loop = outline({{{0, 0}, {4, 4}, {-4, 4}, {0, 0}}});
    const auto loop_area = measure(loop, {}).area(Op::left);
    const Rational expected = abs(winding_moments(loop).area);
    check(loop_area.lower <= expected && loop_area.upper >= expected && expected > 0, "closed cubic");
    const auto inflection = outline({{{0, 0}, {1, 3}, {2, -3}, {3, 0}}, {{3, 0}, {0, 0}}});
    exact(measure(inflection, {}), Op::left, Rational(27, 16));

    // Translate a copy by one unit. The intersection is two equal
    // integrals of x(2-x) on [0,1/2], hence 5/12.
    auto shifted = a;
    for (auto &s : shifted.contours[0])
        for (auto &p : s)
            p.x += 1;
    const auto cross = measure(a, shifted);
    exact(cross, Op::intersection, Rational(5, 12));
    check(cross.iou().lower == Rational(5, 27), "translated caps");
}

void limits() {
    const auto a = parabola();
    const auto b = outline(box(0, 0, 1, 2));
    const auto loose = compare_ink(a, b, {std::nullopt, 0, 0});
    check(loose.certificate && !loose.target_met && loose.certificate->joint_error == Rational(4, 3),
          "unresolved lens");
    check(loose.certificate->min_iou(Rational(1, 4)) == InkDecision::undecided, "unproved threshold");
    auto invalid = a;
    invalid.contours[0].pop_back();
    check(compare_ink(invalid, b).status == InkStatus::invalid_input, "open input");
    invalid = b;
    invalid.units_per_em = 0;
    check(compare_ink(a, invalid).status == InkStatus::invalid_input, "zero upm");
    invalid = b;
    invalid.frame = "canvas";
    check(compare_ink(a, invalid).status == InkStatus::incompatible_frame, "different frames");
    check(compare_ink(a, b, {InkWindow{2, 1, 1, 3}}).status == InkStatus::invalid_input, "reversed clip");
    check(compare_ink(a, b, {std::nullopt, -1}).status == InkStatus::invalid_input, "negative width");
    check(compare_ink(a, b, {std::nullopt, 0, 41}).status == InkStatus::invalid_input, "depth guard");
    ComparisonLimits limits;
    limits.max_certificate_pieces = 6;
    auto partial = compare_ink(a, b, {}, limits);
    check(partial.certificate && !partial.target_met, "recoverable piece limit");
    limits.max_certificate_pieces = 5;
    check(!compare_ink(a, b, {}, limits).certificate, "hard piece limit");
    limits = {};
    limits.max_work = 10;
    const auto low = compare_ink(a, b, {}, limits);
    check(!low.certificate && low.status == InkStatus::limit, "budget");
    limits = {};
    limits.max_intermediate_bits = 1;
    check(compare_ink(a, b, {}, limits).status == InkStatus::limit, "bit cap");
    std::stop_source cancel;
    cancel.request_stop();
    check(compare_ink(a, b, {}, {}, cancel.get_token()).status == InkStatus::cancelled, "cancel");
    bool threw = false;
    try {
        (void)loose.certificate->min_iou(2);
    } catch (const std::invalid_argument &) {
        threw = true;
    }
    check(threw, "out of range threshold");
}

void fonts(const char *before, const char *after, const char *cff) {
    const Font left(before), right(after), postscript(cff);
    const auto a = left.outline(2959), b = right.outline(2960);
    const auto money = measure(a, b);
    const auto iou = money.iou();
    check(iou.lower > Rational(96872047, 100000000) && iou.upper < Rational(96872048, 100000000),
          "lira intersection over union");
    check(money.min_iou(Rational(97, 100)) == InkDecision::fail &&
              money.min_iou(Rational(96, 100)) == InkDecision::pass,
          "lira threshold");
    for (const auto &v : {money.area(Op::added), money.area(Op::removed)})
        check(v.lower > 10826 && v.upper < 10827, "lira absolute changes");
    const auto stem = measure(a, b, {InkWindow{399, 0, 401, 1498}});
    exact(stem, Op::added, 10);
    exact(stem, Op::removed, 10);
    const auto o = left.outline(152);
    const auto o_area = fill_moments(o);
    check(o_area.stop == FillStop::complete && o_area.moments.area == Rational(10417531, 12),
          "exact area of O dieresis");
    exact(measure(o, left.outline(3)), Op::left, o_area.moments.area);
    const auto glyph = postscript.outline(postscript.mappings().at({0x53}));
    const auto expected = fill_moments(glyph);
    const auto range = measure(glyph, {}).area(Op::left);
    check(expected.stop == FillStop::complete && expected.moments.area > 0 &&
              range.lower <= expected.moments.area && range.upper >= expected.moments.area,
          "cff cubic area");
    std::array<std::string, 4> codes{};
    std::vector<std::jthread> threads;
    for (auto &result : codes)
        threads.emplace_back([&a, &b, &result] { result = encode_ink(measure(a, b)); });
    threads.clear();
    for (const auto &s : codes)
        check(s == encode_ink(money), "thread determinism");
}

#ifdef GLYPHOMETRY_TEST_VERIFY
void tampering() {
    using namespace verification;
    auto a = parabola(), b = outline(box(0, 0, 1, 2));
    const InkOptions options{InkWindow{-1, -1, 3, 3}};
    const auto proof = measure(a, b, options);
    auto accept = [&](const InkCertificate &p) { return verify_ink(a, b, p, options.window).accepted; };
    check(accept(proof) && !verify_ink(a, b, proof).accepted, "clip binding");
    check(!verify_ink(b, a, proof, options.window).accepted, "input order");
    auto changed = a;
    changed.units_per_em = 2000;
    check(!verify_ink(changed, b, proof, options.window).accepted, "UPM binding");
    auto bad = proof;
    bad.shared += 1;
    check(!accept(bad), "wrong area");
    bad = proof;
    bad.joint_error += 1;
    check(!accept(bad), "wrong error");
    bad = proof;
    bad.same_chain = !proof.same_chain;
    check(!accept(bad), "false chain identity");
    bad = proof;
    bad.depths = {2, 1, 2, 0, 0, 0, 0, 0};
    check(!accept(bad), "non-dyadic partition");
    bad = proof;
    bad.depths.push_back(0);
    check(!accept(bad), "extra depth");
    bad = proof;
    bad.depths.pop_back();
    check(!accept(bad), "missing leaf");
    bad = proof;
    bad.depths[0] = 255;
    check(!accept(bad), "depth overflow");
    const auto json = encode_ink(proof);
    auto valid = [&](std::string_view s) { return verify_ink_json(a, b, s, options.window).accepted; };
    check(!valid(json + " ") && !valid(json.substr(0, json.size() - 1)) && !valid("{}"), "canonical form");
    auto forged = json;
    forged[forged.find(proof.left_sha256)] = '!';
    check(!valid(forged), "digest tampering");
    forged = json;
    forged[forged.find("\"depths\":\"") + 10] = 'z';
    check(!valid(forged), "hex depth validation");
    const auto limited = compare_ink(a, b, {std::nullopt, 0, 0});
    bad = *limited.certificate;
    check(verify_ink(a, b, bad).accepted && bad.joint_error > 0, "partial certificate replay");
    bad.joint_error = 0;
    check(!verify_ink(a, b, bad).accepted, "forged exact result");
    ComparisonLimits zero;
    zero.max_work = 0;
    check(!verify_ink(a, b, proof, options.window, zero).accepted, "replay work limit");
    std::stop_source cancel;
    cancel.request_stop();
    check(!verify_ink(a, b, proof, options.window, {}, cancel.get_token()).accepted, "cancelled replay");
}
#endif

} // namespace

int main(int argc, char **argv) {
    check(argc == 4, "expected three font files");
    polygons();
    curves();
    limits();
#ifdef GLYPHOMETRY_TEST_VERIFY
    tampering();
#endif
    fonts(argv[1], argv[2], argv[3]);
}
