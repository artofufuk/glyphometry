#include "../fixtures/variable_font.hpp"

#include <glyphometry/area.hpp>
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/variable.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <span>
#include <stdexcept>

namespace {
using namespace glyphometry;
using fixtures::VariableCase;
using fixtures::variable_font;
using Location = std::array<Rational, 2>;

void check(bool ok, const char *message) {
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

void public_api() {
    const Font no_axes(variable_font(VariableCase::no_axes));
    check(!no_axes.is_variable() && !no_axes.outline(1).contours.empty(), "empty axis array is static");
    reject<Unsupported>([&] { (void)VariableFont(no_axes); }, "empty axes accepted as variable");
    const auto bytes = variable_font();
    const Font source(bytes);
    check(source.glyph_count() == 3 && source.units_per_em() == 1000, "variable font inventory");
    check(source.mappings().at({0x49}) == 1 && source.mappings().at({0x2161}) == 2, "variable cmap");
    check(!source.limitation().empty(), "missing static reader limitation");
    reject<Unsupported>([&] { (void)source.outline(1); }, "opened a variable font as static");
    reject<Unsupported>([&] { (void)source.sourced_outline(2); }, "static provenance on variable glyph");

    const VariableFont font(source);
    check(font.font().sha256() == source.sha256(), "changed source identity");
    const auto &space = font.space();
    check(space.axes().size() == 2 && space.axes()[0].tag == "wght" && space.axes()[1].tag == "wdth",
          "unexpected axis order");
    check(space.instances().size() == 2 && space.instances()[1].coordinates == std::vector<Rational>{800, 100},
          "named weight instance");
    const auto stem = font.glyph(1);
    check(stem.glyph_id() == 1 && stem.axis_count() == 2, "compiled glyph identity");
    check(font.outline(0).contours.empty(), "empty glyph");
    check(font.outline(1).contours == stem.at(Location{0, 0}).contours, "default instance");
    check(font.outline(1, {{"wght", 10}}).contours == stem.at(Location{-1, 0}).contours, "clamp and default");
    const Rational half(1, 2);
    const auto peak = font.outline(1, {{"wdth", Rational(225, 2)}, {"wght", 800}});
    check(peak.contours == stem.at(Location{half, half}).contours, "axis remapping at intermediate peak");
    const auto fractional = font.outline(1, {{"wght", 700}, {"wdth", Rational(225, 2)}});
    check(fractional.contours.at(0).at(2).at(0) == Point{Rational(325, 2), 530}, "unrounded IUP midpoint");
    reject<std::invalid_argument>([&] { (void)font.outline(1, {{"slnt", 0}}); }, "ignored unknown axis");
    reject<std::invalid_argument>([&] { (void)stem.at({}); }, "missing normalized coordinates");
    reject<std::invalid_argument>([&] { (void)stem.at(Location{0, 2}); }, "out of range normalized input");
    reject<std::invalid_argument>([&] { (void)stem.continuous(0, half, 0); }, "reversed range");
    reject<std::out_of_range>([&] { (void)stem.breaks(2); }, "out of range axis");
    reject<std::out_of_range>([&] { (void)font.glyph(3); }, "out of range glyph");
    const Rational tiny(1, boost::multiprecision::cpp_int(1) << 600);
    reject<Unsupported>([&] { (void)stem.at(Location{tiny, 0}); }, "unbounded coordinate precision");
}

// Independent formulas in post-avar coordinates. Only the positive
// quadrant has a nonzero tent. Width grows independently on both axes.
Rational tent(const Rational &t) {
    return t <= 0 ? Rational(0) : Rational(1 - abs(2 * t - 1));
}

Contour polygon(const Rational &x, const Rational &y, const Rational &width, const Rational &height) {
    const Point a{x, y}, b{x, y + 500}, c{x + width / 2, y + 500 + height};
    const Point d{x + width, y + 500}, e{x + width, y};
    return {{a, b}, {b, c}, {c, d}, {d, e}, {e, a}};
}

void analytical_grid() {
    // The input buffers and source fonts are gone before the first evaluation.
    const auto stem = VariableFont(variable_font()).glyph(1);
    const auto pair = VariableFont(variable_font()).glyph(2);
    const std::vector<Rational> knots{-1, 0, Rational(1, 2), 1};
    for (std::size_t axis = 0; axis < 2; ++axis) {
        check(stem.breaks(axis) == knots && pair.breaks(axis) == knots, "inherited support knots");
        check(stem.continuous(axis, -1, 1) && pair.continuous(axis, -1, 1), "continuous support");
    }
    for (int i = -6; i <= 6; ++i) {
        for (int j = -6; j <= 6; ++j) {
            const Rational u(i, 6), v(j, 6);
            const Rational w = std::max(u, Rational(0)), d = std::max(v, Rational(0));
            const Rational width = 200 + 100 * w + 40 * d;
            const Rational height = 60 * tent(u) * tent(v);
            const auto a = stem.at(Location{u, v});
            const auto b = pair.at(Location{u, v});
            check(a.units_per_em == 1000 && a.contours.size() == 1 && b.contours.size() == 2,
                  "unexpected topology");
            check(a.contours[0] == polygon(40 + 12 * (w - u), 0, width, height), "simple geometry or phantom");
            // Only the parent phantom affects the composite's origin.
            check(b.contours[0] == polygon(40 + 8 * d, 0, width, height), "first child placement");
            check(b.contours[1] == polygon(540 + 88 * d, 20 * d, width, height), "second child placement");
            const Rational area = -width * (500 + height / 2);
            check(signed_area(a) == area && signed_area(b) == 2 * area, "signed area of varied outlines");
        }
    }
}

void intermediate_peak() {
    const auto stem = VariableFont(variable_font()).glyph(1);
    const Rational half(1, 2);
    const auto p00 = stem.at(Location{0, 0}), p10 = stem.at(Location{1, 0});
    const auto p01 = stem.at(Location{0, 1}), p11 = stem.at(Location{1, 1});
    const auto coarse = area_model({p00, p10, p01, p11}).model.value();
    check(coarse.total.at(half, half) == -135000, "four-corner baseline");
    check(signed_area(stem.at(Location{half, half})) == -143100, "missed intermediate region");

    // Two consecutive off-curve points define a new on-curve point
    // only after gvar has displaced both stored controls.
    const auto curved = VariableFont(variable_font(VariableCase::implied)).glyph(1);
    const auto result = curved.at(Location{half, half});
    const Point mid{Rational(215, 2), 530};
    const auto &path = result.contours.at(0);
    check(path.size() == 4 && path[0] == Segment{{40, 0}, {40, 500}, mid} &&
          path[1] == Segment{mid, {175, 560}, {310, 500}}, "implied point computed before variation");
}

void coincident_nodes() {
    const auto glyph = VariableFont(variable_font(VariableCase::coincident)).glyph(1);
    const auto flat = glyph.at(Location{0, 0});
    const auto peak = glyph.at(Location{Rational(1, 2), Rational(1, 2)});
    check(compatibility(flat, peak).compatible && flat.contours.at(0).size() == 5 &&
          flat.contours[0][1] == Segment{{40, 500}, {40, 500}} &&
          peak.contours[0][1] == Segment{{40, 500}, {40, 560}}, "coincident point identity");
}

void support_boundary() {
    const auto glyph = VariableFont(variable_font(VariableCase::one_sided)).glyph(1);
    const Rational half(1, 2);
    check(glyph.continuous(0, 0, half), "closed peak is continuous from the left");
    check(!glyph.continuous(0, half, 1) && !glyph.continuous(0, 0, 1), "one-sided jump");
    check(glyph.continuous(1, 0, 1), "unrelated axis inherits discontinuity");
    check(glyph.at(Location{half, half}).contours.at(0).at(2).front().y == 560 &&
          glyph.at(Location{half + Rational(1, 65536), half}).contours.at(0).at(2).front().y == 500,
          "discontinuous support boundary");
}

void components() {
    const auto pair = VariableFont(variable_font(VariableCase::attached)).glyph(2);
    const Rational half(1, 2);
    const auto shape = pair.at(Location{half, half});
    const auto &a = shape.contours.at(0), &b = shape.contours.at(1);
    // The parent anchor is point 4 in glyf. Implied on-curve points
    // consume no indices. Vary the components before aligning them.
    check(a.size() == 4 && b.size() == 4 && a[3].front() == Point{314, 0} &&
          b[0].front() == a[3].front() && b[1][1] == Point{449, 560}, "varied point attachment");

    const auto scaled = VariableFont(variable_font(VariableCase::scaled)).glyph(2);
    const auto smaller = scaled.at(Location{half, half});
    check(smaller.contours.at(1).at(0).front() == Point{294, 5} &&
          smaller.contours[1][2].front() == Point{Rational(723, 2), 285}, "scaled component offset");
}

void malformed_inputs() {
    const auto complete = variable_font();
    for (std::size_t n = 0; n < complete.size(); ++n)
        reject<std::runtime_error>([&] { (void)VariableFont(std::span(complete).first(n)); }, "truncated sfnt");
    for (const auto variant : {VariableCase::bad_axis_count, VariableCase::bad_offset, VariableCase::bad_point,
                               VariableCase::bad_attachment, VariableCase::cycle}) {
        const auto bytes = variable_font(variant);
        const GlyphId id = (variant == VariableCase::cycle || variant == VariableCase::bad_attachment) ? 2 : 1;
        reject<std::runtime_error>([&] { (void)VariableFont(bytes).outline(id); }, "malformed variation accepted");
    }
}

} // namespace

int main() {
    try {
        public_api();
        analytical_grid();
        intermediate_peak();
        support_boundary();
        coincident_nodes();
        components();
        malformed_inputs();
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
