#include <glyphometry/glyph_math.hpp>
#include <glyphometry/quadratic_plan.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {
using namespace glyphometry;

void check(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

Outline curve(Point a, Point b, Point c, Point d) {
    Outline o;
    o.units_per_em = 2048;
    o.frame = "test";
    o.contours = {{{a, b, c, d}, {d, a}}, {{a, b, a}}};
    return o;
}

// Recover the peak squared error from a rational sample. The normalized
// residual at 1/4 is 3D/64, hence the factor (64/3)^2 / 432.
Rational verify_piece(const Segment &source, const Segment &piece, std::size_t j, std::size_t n) {
    check(piece.size() == 3, "expected quadratic");
    const auto original = subsegment(source, Rational(j, n), Rational(j + 1, n));
    const auto residual = [&](const Rational &t) {
        const auto p = evaluate(original, t);
        const auto q = evaluate(piece, t);
        return Point{p.x - q.x, p.y - q.y};
    };
    check(residual(0) == Point{} && residual(Rational(1, 2)) == Point{} && residual(1) == Point{},
          "endpoints and midpoint");
    const auto d = residual(Rational(1, 4));
    check(residual(Rational(3, 4)) == Point{-d.x, -d.y}, "antisymmetric error");
    return (d.x * d.x + d.y * d.y) * 256 / 243;
}

void correspondence() {
    std::array masters{curve({}, {1, 2}, {2, 4}, {3, 6}), curve({7, 3}, {12, -1}, {-11, 0}, {14, 3}),
                       curve({7, 3}, {12, -1}, {-11, 0}, {14, 3})};
    const Rational tolerance(1, 7);
    const auto result = quadratic_plan(masters, tolerance);
    const auto &plan = result.plan.value();
    check(plan.masters.size() == 3 && plan.ranges.size() == 3, "source shape");
    const auto &r = plan.ranges.front();
    check(!r.contour && !r.segment && !r.first && r.count > 1 && r.master == 1, "first limiting master");
    check(plan.ranges[1].first == r.count && plan.ranges[1].segment == 1 && plan.ranges[1].count == 1 &&
          plan.ranges[1].error2 == 0, "line offset");
    check(plan.ranges[2].contour == 1 && !plan.ranges[2].first && !plan.ranges[2].segment &&
          plan.ranges[2].count == 1 && plan.ranges[2].error2 == 0, "new contour");
    const auto peak = [&](const Outline &input, const Outline &output) {
        check(output.units_per_em == 2048 && output.frame == "test", "coordinate frame");
        const auto &path = output.contours[0];
        check(path.size() == r.count + 1 && path.back() == input.contours[0].back() &&
              output.contours[1] == input.contours[1], "unchanged lines and quadratics");
        Rational error = 0;
        for (std::size_t j = 0; j < r.count; ++j) {
            const auto actual = verify_piece(input.contours[0][0], path[j], j, r.count);
            check(!j || actual == error, "constant piece error");
            error = actual;
        }
        return error;
    };
    for (std::size_t m = 0; m < masters.size(); ++m) {
        const auto error = peak(masters[m], plan.masters[m]);
        check(error <= r.error2 && (m != r.master || error == r.error2), "error witness");
    }
    const auto direct = to_quadratics(masters[1], tolerance).value();
    check(direct.contours == plan.masters[1].contours && r.error2 <= tolerance * tolerance, "minimal count");
    check(to_quadratics(masters[0], tolerance)->contours[0].size() < direct.contours[0].size(),
          "independent partitions differ");
    for (int i = 0; i <= 16; ++i) {
        const Rational t(i, 16);
        const auto input = interpolate(masters[0], masters[1], t).value();
        const auto output = interpolate(plan.masters[0], plan.masters[1], t).value();
        check(peak(input, output) == t * t * r.error2, "error under interpolation");
    }
    check(result.stats.certificate_pieces == masters.size() * (r.count + 2), "aggregate cost");
}

void near_threshold() {
    using boost::multiprecision::cpp_int;
    const std::array masters{curve({}, {}, {}, {36, 0})};
    const cpp_int scale = cpp_int{1} << 120;
    const cpp_int root = boost::multiprecision::sqrt(cpp_int(3 * scale * scale));
    const auto low = quadratic_plan(masters, Rational(root, scale));
    const auto high = quadratic_plan(masters, Rational(root + 1, scale));
    check(low.plan->ranges[0].count == 2 && low.plan->ranges[0].error2 == Rational(3, 64),
          "strictly below sqrt(3)");
    check(high.plan->ranges[0].count == 1 && high.plan->ranges[0].error2 == 3, "strictly above sqrt(3)");
}

// Each loop's third difference is (3a, 0), so cost(a,n) = a^2/(48 n^6).
// Try every positive three-way allocation, including leaving space unused.
void exhaustive() {
    constexpr std::array values{0, 1, 2, 8, 27};
    std::array<std::array<Rational, 8>, values.size()> cost;
    for (std::size_t i = 0; i < values.size(); ++i)
        for (int n = 1; n <= 7; ++n)
            cost[i][n] = Rational(values[i] * values[i], 48 * n * n * n * n * n * n);
    const auto loop = [&](std::size_t i) { return Segment{{}, {values[i], 0}, {}, {}}; };
    for (std::size_t i = 0; i < values.size(); ++i)
        for (std::size_t j = 0; j < values.size(); ++j)
            for (std::size_t k = 0; k < values.size(); ++k) {
                std::array<Outline, 2> input;
                input[0].contours = {{loop(i), loop(0), loop(k)}};
                input[1].contours = {{loop(0), loop(j), loop(k)}};
                for (std::size_t cap = 3; cap <= 9; ++cap) {
                    std::pair<Rational, std::size_t> best{100, 0};
                    for (std::size_t a = 1; a <= cap - 2; ++a)
                        for (std::size_t b = 1; b <= cap - a - 1; ++b)
                            for (std::size_t c = 1; c <= cap - a - b; ++c)
                                best = std::min(best, {std::max({cost[i][a], cost[j][b], cost[k][c]}), a + b + c});
                    const auto result = quadratic_plan_for_budget(input, cap);
                    const auto &plan = result.plan.value();
                    const auto &r = plan.ranges;
                    check(r[0].error2 == cost[i].at(r[0].count) && r[1].error2 == cost[j].at(r[1].count) &&
                          r[2].error2 == cost[k].at(r[2].count), "per-segment cost");
                    const auto count = r[0].count + r[1].count + r[2].count;
                    check(best.first == std::max({r[0].error2, r[1].error2, r[2].error2}) && best.second == count &&
                          count == plan.masters[0].contours[0].size() && count == plan.masters[1].contours[0].size(),
                          "minimax allocation and tie break");
                }
            }
}

void contracts() {
    using S = StopReason;
    const auto reject = [](const QuadraticPlanResult &r, S reason) {
        check(!r.plan && r.stop_reason == reason, "missing or wrong stop reason");
    };
    reject(quadratic_plan({}, 1), S::incompatible_masters);
    const std::array<Outline, 1> empty{};
    check(quadratic_plan_for_budget(empty, 0).plan->masters[0].contours.empty(), "empty glyph");
    const auto a = curve({}, {}, {}, {36, 0});
    std::array input{a, a};
    auto &b = input[1];
    ++b.units_per_em;
    reject(quadratic_plan(input, 1), S::incompatible_units);
    b = a;
    b.frame = "other";
    reject(quadratic_plan(input, 1), S::incompatible_frames);
    b = a;
    b.contours.pop_back();
    reject(quadratic_plan(input, 1), S::incompatible_masters);
    b = a;
    b.contours[0][0].erase(b.contours[0][0].begin() + 1);
    reject(quadratic_plan(input, 1), S::incompatible_masters);
    b = a;
    b.contours[0][0][0].x = -1;
    reject(quadratic_plan(input, 1), S::invalid_outline);
    b = a;
    b.contours[1][0].clear();
    reject(quadratic_plan(input, 1), S::invalid_outline);
    b = a;
    for (int tolerance : {0, -1}) {
        try {
            (void)quadratic_plan(input, tolerance);
            check(false, "invalid tolerance accepted");
        } catch (const std::invalid_argument &) {}
    }
    ComparisonLimits limits;
    limits.max_certificate_pieces = 7;
    reject(quadratic_plan(input, 1, limits), S::certificate_limit);
    reject(quadratic_plan_for_budget(input, 4, limits), S::certificate_limit);
    reject(quadratic_plan_for_budget(input, 2), S::certificate_limit);
    limits.max_certificate_pieces = 8;
    check(quadratic_plan(input, 1, limits).plan.has_value(), "output exactly at cap");
    limits.max_certificate_pieces = std::numeric_limits<std::size_t>::max();
    reject(quadratic_plan(input, Rational(1, boost::multiprecision::cpp_int(1) << 400), limits),
           S::certificate_limit);
    limits.max_work = 2;
    reject(quadratic_plan(input, 1, limits), S::work_limit);
    limits = {};
    limits.max_coordinate_bits = 5;
    reject(quadratic_plan(input, 1, limits), S::coordinate_bits);
    limits = {};
    limits.max_intermediate_bits = 4;
    reject(quadratic_plan(input, 1, limits), S::intermediate_bits);
    std::stop_source stop;
    stop.request_stop();
    reject(quadratic_plan(input, 1, {}, stop.get_token()), S::cancelled);
}
} // namespace

int main() try {
    correspondence();
    near_threshold();
    exhaustive();
    contracts();
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
