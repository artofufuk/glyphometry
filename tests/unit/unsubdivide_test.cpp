#include <glyphometry/unsubdivide.hpp>
#include <glyphometry/glyph_math.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace glyphometry;

void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

Outline drawing(const Segment &a, const Segment &b) {
    Outline o;
    o.frame = "editor";
    o.units_per_em = 2048;
    o.contours = {{{{0, 0}, {0, 7}}, {{0, 7}, {0, 0}}}, {a, b}};
    if (b.back() != a.front())
        o.contours.back().push_back({b.back(), a.front()});
    return o;
}

Outline divided(const Segment &parent, const Rational &t) {
    const auto [a, b] = split(parent, t);
    return drawing(a, b);
}

void failed(const UnsubdivideResult &result, StopReason reason) {
    require(result.stop_reason == reason && !result.parameter && result.masters.empty(), "unexpected partial edit");
}

void example() {
    const Segment a{{0, 0}, {3, 6}, {6, 10}, {9, 12}};
    const Segment b{{9, 12}, {15, 16}, {21, 12}, {27, 0}};
    const Segment parent{{0, 0}, {9, 18}, {18, 18}, {27, 0}};
    const std::array masters{drawing(a, b)};
    const auto result = unsubdivide(masters, 1, 1);
    require(result.parameter == Rational(1, 3) && result.stop_reason == StopReason::none, "known cut");
    const auto &o = result.masters.at(0);
    const Segment line{parent.back(), parent.front()};
    require(o.units_per_em == 2048 && o.frame == "editor" && o.contours.front() == masters[0].contours.front(),
            "unaffected metadata and contour");
    require(o.contours.back() == Contour{parent, line}, "recovered control polygon");
    require(masters[0].contours.back() == Contour{a, b, line}, "inputs are immutable");

    auto wrap = masters;
    auto &path = wrap[0].contours[1];
    std::rotate(path.begin(), path.begin() + 1, path.end());
    const auto rotated = unsubdivide(wrap, 1, 0);
    require(rotated.parameter == result.parameter && rotated.masters.at(0).contours[1] == Contour{line, parent},
            "wraparound changes the start point");
    const std::array reversed_pair{drawing(reversed(b), reversed(a))};
    const auto backward = unsubdivide(reversed_pair, 1, 1);
    require(backward.parameter == Rational(2, 3) && backward.masters.at(0).contours[1][0] == reversed(parent),
            "reversed cut");

    auto altered = masters;
    altered[0].contours[1][0][1].y += Rational(1, boost::multiprecision::cpp_int(1) << 129);
    failed(unsubdivide(altered, 1, 1), StopReason::none); // Same join tangents.
}

void stationary() {
    const Point z{};
    // The coordinate polynomials (5t-2)^2 and (5t-2)^3 have a stationary
    // seam at t=2/5. The first useful derivative is of order 2 or 3.
    const std::array quadratic{drawing({{0, 4}, z, z}, {z, z, {0, 9}})};
    const auto a = unsubdivide(quadratic, 1, 1);
    require(a.parameter == Rational(2, 5) && a.masters.at(0).contours[1][0] == Segment{{0, 4}, {0, -6}, {0, 9}},
            "stationary quadratic");
    const auto flat = drawing({z, z, z, z}, {z, z, z, z});
    const auto cubic = drawing({{-8, 0}, z, z, z}, {z, z, z, {27, 0}});
    auto padded = flat;
    padded.contours[1].push_back({z, z});
    const std::array mixed{padded, cubic, padded};
    const auto b = unsubdivide(mixed, 1, 1);
    const Segment expected{{-8, 0}, {12, 0}, {-18, 0}, {27, 0}};
    require(b.parameter == Rational(2, 5) && b.masters.at(1).contours[1][0] == expected,
            "constant masters do not constrain the cut");
    const auto all = unsubdivide(std::array{flat, flat}, 1, 1);
    require(all.parameter == Rational(1, 2) && all.masters.at(1).contours[1] == Contour{{z, z, z, z}},
            "deterministic constant cut");
    for (const auto &o : {drawing({{2, 0}, z, z}, {z, z, {1, 0}}),
                          drawing({{-2, 0}, z, z, z}, {z, z, z, {1, 0}}),
                          drawing({z, z}, {z, {1, 0}}), drawing({{1, 0}, z}, {z, {1, 0}}),
                          drawing({{1, 0}, z}, {z, {0, 1}})})
        failed(unsubdivide(std::array{o}, 1, 1), StopReason::none);
}

void degrees_and_masters() {
    for (const auto &s : {Segment{{0, 0}, {18, 0}}, Segment{{7, -3}, {2, 11}, {0, 0}}}) {
        const auto raised = [](Segment q, std::size_t n) {
            while (q.size() < n)
                q = elevate(q);
            return q;
        };
        const auto [a, b] = split(s, Rational(1, 3));
        for (auto i = s.size(); i <= 4; ++i)
            for (auto j = s.size(); j <= 4; ++j) {
                const auto pair = drawing(raised(a, i), raised(b, j));
                const auto result = unsubdivide(std::array{pair}, 1, 1);
                require(result.parameter == Rational(1, 3) &&
                        result.masters.at(0).contours[1][0] == raised(s, std::max(i, j)), "mixed degrees");
            }
    }
    const Segment p{{0, 0}, {3, 8}, {7, -2}, {6, 9}};
    const auto first = divided(p, Rational(1, 3));
    const auto second = divided(p, Rational(2, 3));
    require(unsubdivide(std::array{first}, 1, 1).parameter && unsubdivide(std::array{second}, 1, 1).parameter,
            "individual cuts");
    failed(unsubdivide(std::array{first, second}, 1, 1), StopReason::none);

    for (std::size_t n = 2; n <= 4; ++n) {
        const Segment parent(p.begin(), p.begin() + n);
        const auto other = transformed(parent, {2, -1, 1, 3, -2, 7});
        for (int denominator = 2; denominator <= 12; ++denominator) {
            for (int k = 1; k < denominator; ++k) {
                const Rational cut(k, denominator);
                const std::array masters{divided(parent, cut), divided(other, cut)};
                const auto r = unsubdivide(masters, 1, 1);
                require(r.parameter == cut && r.masters.at(0).contours[1][0] == parent &&
                        r.masters.at(1).contours[1][0] == other, "round trip");
                for (const auto &t : {Rational(-2, 3), Rational(1, 2), Rational(4, 3)}) {
                    const auto original = interpolate(masters[0], masters[1], t).value();
                    const auto merged = interpolate(r.masters[0], r.masters[1], t).value();
                    const auto [a, b] = split(merged.contours[1][0], cut);
                    require(a == original.contours[1][0] && b == original.contours[1][1], "affine blend");
                }
            }
        }
    }
}

void contracts() {
    using S = StopReason;
    const auto a = divided({{2, 0}, {7, 12}, {12, 4}}, Rational(1, 2));
    const std::array input{a, a};
    auto b = a;
    ++b.units_per_em;
    failed(unsubdivide(std::array{a, b}, 1, 1), S::incompatible_units);
    b = a;
    b.frame = "alternate";
    failed(unsubdivide(std::array{a, b}, 1, 1), S::incompatible_frames);
    b = a;
    b.contours[0][0] = elevate(b.contours[0][0]);
    failed(unsubdivide(std::array{a, b}, 1, 1), S::incompatible_masters);
    b = a;
    b.contours[1].pop_back();
    failed(unsubdivide(std::array{a, b}, 1, 1), S::invalid_outline);
    b.contours[1] = {{{}, {1, 1}, {}}};
    failed(unsubdivide(std::array{b}, 1, 0), S::invalid_outline);
    failed(unsubdivide({}, 0, 0), S::incompatible_masters);
    failed(unsubdivide(input, 2, 0), S::invalid_outline);
    failed(unsubdivide(input, 1, std::numeric_limits<std::size_t>::max()), S::invalid_outline);
    failed(unsubdivide(input, 1, 1, {.max_segments = 4}), S::segment_limit);
    failed(unsubdivide(input, 1, 1, {.max_coordinate_bits = 2}), S::coordinate_bits);
    failed(unsubdivide(input, 1, 1, {.max_intermediate_bits = 1}), S::intermediate_bits);
    failed(unsubdivide(input, 1, 1, {.max_certificate_pieces = 7}), S::certificate_limit);
    const auto done = unsubdivide(input, 1, 1, {.max_certificate_pieces = 8});
    require(done.parameter && done.stats.certificate_pieces == 8 && done.stats.left_segments == 5 &&
            done.stats.right_segments == 4, "piece accounting");
    failed(unsubdivide(input, 1, 1, {.max_work = done.stats.work - 1}), S::work_limit);
    std::stop_source stop;
    stop.request_stop();
    failed(unsubdivide(input, 1, 1, {}, stop.get_token()), S::cancelled);
}
} // namespace

int main() try {
    example();
    stationary();
    degrees_and_masters();
    contracts();
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
