#include <glyphometry/font.hpp>
#include <glyphometry/paired_clearance_verifier.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace glyphometry;

void expect(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

bool contains(const GapInterval &r, const Rational &x) { return r.lower <= x && x <= r.upper; }

Contour rectangle(Rational x0, Rational y0, Rational x1, Rational y1) {
    return {{{x0, y0}, {x1, y0}}, {{x1, y0}, {x1, y1}}, {{x1, y1}, {x0, y1}}, {{x0, y1}, {x0, y0}}};
}

struct Parts {
    Outline body, left, right;
};

PairedClearanceProof checked(const Parts &p, const PairedClearanceQuery &q) {
    const auto r = paired_clearance(p.body, p.left, p.right, q);
    if (!r.proof)
        throw std::runtime_error("missing paired clearance: " + r.reason);
    std::string reason;
    if (!verification::verify_paired_clearance(p.body, p.left, p.right, q, *r.proof, reason))
        throw std::runtime_error("replay failed: " + reason);
    return *r.proof;
}

void rejected(const Parts &p, const PairedClearanceQuery &q, const PairedClearanceProof &proof) {
    std::string reason;
    expect(!verification::verify_paired_clearance(p.body, p.left, p.right, q, proof, reason),
           "accepted an incorrect certificate");
}

Parts parabolic_roof() {
    Parts p;
    // Across both caps y = 10 - x^2/8. Mark heights are measured from their lower edges.
    p.body.contours = {{{{-8, -12}, {8, -12}},
                        {{8, -12}, {8, 2}},
                        {{8, 2}, {4, 10}, {0, 10}},
                        {{0, 10}, {-4, 10}, {-8, 2}},
                        {{-8, 2}, {-8, -12}}}};
    p.left.contours = {rectangle(-5, 12, -4, 13)};
    p.right.contours = {rectangle(4, 12, 5, 13)};
    return p;
}

void analytic_controls() {
    auto p = parabolic_roof();
    const PairedClearanceQuery q{{-1, 1}, Rational(113, 32), 28};
    const auto proof = checked(p, q);
    const Rational half(1, 2);
    // The bottleneck is 2 + (4 - |s|)^2/8 on [-1,1].
    expect(contains(proof.optimum_x, 0) && contains(proof.optimum_gap, 4), "missed exact optimum");
    expect(proof.feasible_outer && contains(*proof.feasible_outer, -half) &&
               contains(*proof.feasible_outer, half),
           "lost a feasible endpoint");
    expect(proof.feasible_inner && contains(*proof.feasible_inner, 0) &&
               proof.feasible_inner->lower >= -half && proof.feasible_inner->upper <= half,
           "wrong inner enclosure");

    auto bad = proof;
    bad.optimum_x = {half, half + Rational(1, 16)};
    rejected(p, q, bad);
    bad = proof;
    bad.optimum_gap = {5, 6};
    rejected(p, q, bad);
    bad = proof;
    bad.feasible_outer = GapInterval{-half, 0};
    rejected(p, q, bad);
    bad = proof;
    bad.feasible_inner = GapInterval{-1, 1};
    rejected(p, q, bad);
    bad = proof;
    bad.feasible_inner.reset();
    bad.feasible_outer.reset();
    rejected(p, q, bad);

    const auto tangent = checked(p, {{-1, 1}, 4, 28});
    expect(tangent.feasible_outer && contains(*tangent.feasible_outer, 0), "excluded an isolated equality");
    if (tangent.feasible_inner)
        expect(tangent.feasible_inner->lower == 0 && tangent.feasible_inner->upper == 0,
               "widened tangent contact");
    const auto empty = checked(p, {{-1, 1}, 5, 28});
    expect(!empty.feasible_inner && !empty.feasible_outer, "failed to prove empty threshold");
    const auto all = checked(p, {{-1, 1}, 3, 28});
    expect(all.feasible_inner == std::optional<GapInterval>{{-1, 1}}, "missed full domain");

    auto endpoint = checked(p, {{half, 1}, 3, 28});
    expect(contains(endpoint.optimum_x, half) && contains(endpoint.optimum_gap, Rational(113, 32)),
           "right-hand domain optimum");
    endpoint = checked(p, {{-1, -half}, 3, 28});
    expect(contains(endpoint.optimum_x, -half) && contains(endpoint.optimum_gap, Rational(113, 32)),
           "left-hand domain optimum");

    // Scale axes independently, translate the whole drawing and reverse all paths.
    for (auto *part : {&p.body, &p.left, &p.right}) {
        for (auto &c : part->contours) {
            std::reverse(c.begin(), c.end());
            for (auto &s : c) {
                std::reverse(s.begin(), s.end());
                for (auto &pt : s) {
                    pt.x = 3 * pt.x + 19;
                    pt.y = 2 * pt.y - 7;
                }
            }
        }
    }
    const auto scaled = checked(p, {{-3, 3}, 2 * q.threshold, 28});
    expect(contains(scaled.optimum_x, 0) && contains(scaled.optimum_gap, 8) && scaled.feasible_outer &&
               contains(*scaled.feasible_outer, -3 * half) && contains(*scaled.feasible_outer, 3 * half),
           "lost affine covariance");
}

void cubic_equality() {
    auto p = parabolic_roof();
    p.body.contours[0][2] = {{8, 2}, {3, 7}, {1, 10}, {0, 10}};
    p.body.contours[0][3] = {{0, 10}, {-1, 10}, {-3, 7}, {-8, 2}};
    const PairedClearanceQuery q{{-1, 1}, 2, 24};
    // Reflection makes zero the unique maximizer. At either inner edge
    // 2t^3 + 3t^2 + 3t = 4 has an irrational root strictly between 0 and 1.
    auto claim = checked(p, q);
    claim.optimum_x = {0, 0};
    std::string reason;
    if (!verification::verify_paired_clearance(p.body, p.left, p.right, q, claim, reason))
        throw std::runtime_error("lost exact cubic reflection: " + reason);
    // This perturbation preserves the support class but moves the crossing.
    const Rational step = Rational(1) / (boost::multiprecision::cpp_int(1) << 100);
    for (auto &s : p.right.contours[0])
        for (auto &point : s)
            point.y += step;
    claim.optimum_gap = {2, 10};
    rejected(p, q, claim);
}

void unavailable_controls() {
    const auto p = parabolic_roof();
    const PairedClearanceQuery q{{-1, 1}, 3, 24};
    const auto proof = checked(p, q);
    auto check = [&](const Parts &drawn, const PairedClearanceQuery &query) {
        expect(!paired_clearance(drawn.body, drawn.left, drawn.right, query).proof, "unexpected certificate");
        rejected(drawn, query, proof);
    };
    auto malformed = p;
    malformed.left.contours.front() = {{{-5, 12}, {-4, 12}}, {{-4, 12}, {-4, 13}}, {{-4, 13}, {-5, 12}}};
    check(malformed, q);
    auto masked = p;
    // The extra roof masks the left cap near the upper shift limit only.
    masked.body.contours.push_back(rectangle(Rational(-13, 4), 14, Rational(-25, 8), 15));
    check(masked, q);
    auto mixed = p;
    mixed.right.units_per_em = 2048;
    check(mixed, q);
    check(p, {{1, -1}, 3, 24});
}

void natural_control(const std::filesystem::path &path) {
    Font font(path);
    expect(font.sha256() == "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22",
           "unrecognized natural fixture");
    const auto gid = font.mappings().at({0xD6});
    expect(gid == 152, "unexpected natural gid");
    const auto original = font.outline(gid);
    expect(original.contours.size() == 4, "incomplete natural roles");
    Parts p{original, original, original};
    p.body.contours.resize(2);
    p.left.contours = {original.contours.at(3)};
    p.right.contours = {original.contours.at(2)};
    const Point crest{807, 1520};
    expect(p.body.contours[1].at(7) == Segment{{Rational(607, 2), Rational(2619, 2)}, {492, 1520}, crest} &&
               p.body.contours[1].at(0) == Segment{crest, {1121, 1520}, {1309, Rational(2619, 2)}},
           "natural quadratic coefficients changed");
    expect(p.left.contours[0].at(2) == Segment{{713, 1667}, {510, 1667}} &&
               p.right.contours[0].at(2) == Segment{{1104, 1667}, {901, 1667}},
           "natural floors changed");
    const PairedClearanceQuery q{{-32, 32}, 152, 32};
    const auto proof = checked(p, q);
    expect(proof.feasible_inner && proof.feasible_outer, "missing natural threshold bounds");

    // At threshold, the two cap parameters are both sqrt(10/421). Remove
    // the radical analytically and compare rational shifts without rounding.
    auto after_first = [](const Rational &s) {
        const Rational b = s + 94 + Rational(1260, 421);
        return b >= 0 && 421 * b * b >= 10 * 628 * 628;
    };
    auto before_last = [](const Rational &s) {
        const Rational a = 94 + Rational(1265, 421) - s;
        return a >= 0 && 421 * a * a >= 10 * 630 * 630;
    };
    const auto &inner = *proof.feasible_inner;
    const auto &outer = *proof.feasible_outer;
    // Both threshold endpoints are irrational, so strict exclusion of the
    // rational outer endpoints here follows from the exact squared tests.
    expect(!after_first(outer.lower) && !before_last(outer.upper) && after_first(inner.lower) &&
               before_last(inner.upper),
           "natural threshold endpoint mismatch");
    for (const int n : {1, 2, 4, 8, 16}) {
        std::vector<int> ticks;
        for (int i = -32 * n; i <= 32 * n; ++i) {
            const Rational s(i, n);
            const bool feasible = after_first(s) && before_last(s);
            expect(contains(inner, s) == feasible && contains(outer, s) == feasible,
                   "unresolved natural grid point");
            if (feasible)
                ticks.push_back(i);
        }
        const std::vector<int> expected = n == 16  ? std::vector<int>{-3, -2}
                                          : n == 8 ? std::vector<int>{-1}
                                                   : std::vector<int>{};
        expect(ticks == expected, "unexpected grid feasibility");
        std::cout << "step=1/" << n << " feasible=" << ticks.size() << '\n';
    }
    std::array<bool, 65> left_grid{}, right_grid{};
    for (int s = -32; s <= 32; ++s) {
        left_grid[s + 32] = before_last(s);
        right_grid[s + 32] = after_first(s);
    }
    int min_expansion = 65, centered_expansion = 65;
    for (int l = -32; l <= 32; ++l) {
        for (int r = -32; r <= 32; ++r) {
            if (!left_grid[l + 32] || !right_grid[r + 32])
                continue;
            min_expansion = std::min(min_expansion, r - l);
            if (r + l == 0)
                centered_expansion = std::min(centered_expansion, r - l);
        }
    }
    expect(min_expansion == 1 && centered_expansion == 2 && left_grid[31] && right_grid[32] && right_grid[33],
           "wrong integer spacing cost");
    std::cout << "independent_integer_expansion=" << min_expansion
              << " centered_integer_expansion=" << centered_expansion << '\n';

    // Equal heights imply equal nonnegative parameters. Adding their two
    // horizontal offsets gives 188 = 1258 t - 505 t^2/2, increasing on [0,1].
    Rational lo = 0, hi = 1;
    for (int i = 0; i < 96; ++i) {
        const Rational t = (lo + hi) / 2;
        if (2516 * t - 505 * t * t < 376)
            lo = t;
        else
            hi = t;
    }
    auto shift = [](const Rational &t) -> Rational { return 94 - 630 * t + Rational(253, 2) * t * t; };
    auto gap = [](const Rational &t) -> Rational { return 147 + Rational(421, 2) * t * t; };
    expect(contains(proof.optimum_x, shift(hi)) && contains(proof.optimum_x, shift(lo)) &&
               contains(proof.optimum_gap, gap(lo)) && contains(proof.optimum_gap, gap(hi)),
           "missed independent natural optimum");
    expect(proof.optimum_gap.lower > q.threshold && proof.optimum_x.upper < 0 && proof.optimum_x.lower > -1,
           "failed to distinguish sub-unit optimum");
}
} // namespace

int main(int argc, char **argv) try {
    expect(argc == 2, "expected dejavu sans 2.35");
    analytic_controls();
    cubic_equality();
    unavailable_controls();
    natural_control(argv[1]);
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
