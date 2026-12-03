#include <glyphometry/geometry.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace glyphometry;

void check(bool condition, std::string_view message) {
    if (!condition)
        throw std::runtime_error(std::string(message));
}

Contour polygon(const std::vector<Point> &points) {
    Contour contour;
    for (std::size_t i = 0; i < points.size(); ++i)
        contour.push_back({points[i], points[(i + 1) % points.size()]});
    return contour;
}

Outline shape(std::vector<Contour> contours) {
    return {1000, "glyph-origin-x-right-y-up", std::move(contours)};
}

Contour reversed(Contour contour) {
    std::reverse(contour.begin(), contour.end());
    for (auto &segment : contour)
        std::reverse(segment.begin(), segment.end());
    return contour;
}

Outline move(Outline outline, const Point &delta) {
    for (auto &contour : outline.contours)
        for (auto &segment : contour)
            for (auto &p : segment) {
                p.x += delta.x;
                p.y += delta.y;
            }
    return outline;
}

void check_witness(const Outline &a, const Outline &b, const Result &r) {
    check(r.decision == "different" && r.witness && r.winding, "missing witness");
    const auto x = winding_at(a, *r.witness), y = winding_at(b, *r.witness);
    check(x.has_value() && y.has_value(), "witness on trace");
    check((*x == 0) != (*y == 0), "witness failed to separate ink");
    check(*r.winding == std::array{*x, *y}, "incorrect winding numbers");
}

void translation_cases() {
    const Contour outer = {{{0, 0}, {30, -26}, {60, 0}},
                           {{60, 0}, {60, 40}},
                           {{60, 40}, {30, 66}, {0, 40}},
                           {{0, 40}, {0, 0}}};
    const Contour hole = polygon({{20, 10}, {20, 30}, {40, 30}, {40, 10}});
    const auto a = shape({outer, hole});
    const Rational tiny = Rational(1) / (boost::multiprecision::cpp_int(1) << 36);
    for (const Point &delta :
         {Point{0, 1}, Point{-1, 0}, Point{1, -2}, Point{tiny, 0}, Point{1000, -1000}}) {
        const auto b = move(a, delta);
        const auto r = compare(a, b);
        check(r.method == "translated_witness" && r.translation == delta, "translation vector");
        check_witness(a, b, r);
        auto rotated = b;
        for (auto &contour : rotated.contours) {
            std::rotate(contour.begin(), std::next(contour.begin()), contour.end());
            contour = reversed(std::move(contour));
        }
        std::reverse(rotated.contours.begin(), rotated.contours.end());
        check(compare(a, rotated).translation == delta, "reordered translation");
    }
    auto changed = a;
    changed.contours.back() = move(shape({hole}), Point{3, 0}).contours.front();
    check(!compare(a, changed).translation, "hole motion labelled as uniform translation");
    auto empty = shape({outer, reversed(outer)});
    check(compare(empty, move(empty, {5, 4})).decision == "equal", "cancelled outline");
}

void winding_cases() {
    Outline q = shape({{{{0, 0}, {5, 10}, {10, 0}}, {{10, 0}, {0, 0}}}});
    check(winding_at(q, {5, 4}) == -1 && winding_at(q, {5, 6}) == 0, "quadratic winding");
    check(!winding_at(q, {5, 5}) && !winding_at(q, {5, 0}), "quadratic or line boundary");
    Outline c = shape({{{{0, 0}, {12, 12}, {-12, 12}, {0, 0}}}});
    check(winding_at(c, {0, 4}) == 1 && winding_at(c, {0, 11}) == 0, "cubic winding");
    check(!winding_at(c, {0, 9}), "cubic boundary");
    auto moved = move(c, {0, -1});
    auto r = compare(c, moved);
    check(r.translation == Point{0, -1}, "single cubic translation");
    check_witness(c, moved, r);
    // A split quadratic carries the same ink, but has no shared primitive chain.
    auto split = shape({{{{0, 0}, {Rational(5) / 2, 5}, {5, 5}},
                         {{5, 5}, {Rational(15) / 2, 5}, {10, 0}},
                         {{10, 0}, {0, 0}}}});
    check(compare(q, split).method == "exact_bezier_representation", "split quadratic equality");
}

void polygon_cases() {
    auto square = polygon({{0, 0}, {10, 0}, {10, 10}, {0, 10}});
    auto left = polygon({{0, 0}, {5, 0}, {5, 10}, {0, 10}});
    auto right = polygon({{5, 0}, {10, 0}, {10, 10}, {5, 10}});
    auto a = shape({square});
    check(compare(a, shape({left, right})).method == "complete_polygon_slabs", "split square");
    check(compare(a, shape({square, square})).decision == "equal", "winding magnitude changed");
    check(compare(a, shape({reversed(square)})).decision == "equal", "global reversal");
    auto bow = shape({polygon({{0, 0}, {10, 10}, {0, 10}, {10, 0}})});
    auto crossing = compare(bow, a);
    check(crossing.method == "polygon_slab_witness", "self crossing slab");
    check_witness(bow, a, crossing);
    auto line = shape({polygon({{9, 9}, {2, 2}, {0, 0}})});
    check(compare(line, move(line, {1, 2})).decision == "equal", "translated retrace");
    auto b = shape({left});
    auto manual = compare(a, b, {{9, 6}});
    check(manual.witness == Point{9, 6}, "manual witness");
    check(compare(a, b, std::vector<Point>(33, Point{999, 999})).method ==
              "explicit_witness_budget",
          "manual witness budget");
}

void input_cases() {
    auto empty = shape({});
    auto a = shape({polygon({{0, 0}, {1, 0}, {1, 1}})});
    auto b = a;
    b.frame = "different";
    check(compare(a, b).method == "different_coordinate_frames", "frame mismatch");
    b = a;
    b.units_per_em = 2048;
    check(compare(a, b).method == "different_units_per_em", "upem mismatch");
    b = a;
    b.contours.front().front().front() = {0, 1};
    bool rejected = false;
    try {
        (void)compare(a, b);
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    check(rejected, "open contour accepted");
    std::vector<Point> p(257, Point{});
    auto dense = shape({polygon(p)});
    check(compare(dense, dense).decision == "equal", "direct equality above expensive search budget");
    // 191 sloping sides require more than 18,000 edge-pair checks.
    p.resize(192);
    for (std::size_t i = 0; i < p.size(); ++i)
        p[i] = {i, i % 2};
    check(compare(shape({polygon(p)}), empty).method == "polygon_pair_budget", "edge-pair budget");
}
} // namespace

int main() {
    try {
        translation_cases();
        winding_cases();
        polygon_cases();
        input_cases();
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
