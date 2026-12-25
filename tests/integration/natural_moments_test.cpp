#include <glyphometry/font.hpp>
#include <glyphometry/measure.hpp>

#include <array>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace glyphometry;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

struct Moments {
    Rational area{}, x{}, y{};
};

Point interpolate(const Point &a, const Point &b, const Rational &t) {
    return {(1 - t) * a.x + t * b.x, (1 - t) * a.y + t * b.y};
}

struct Sample {
    Point position, derivative;
};

Sample evaluate(const Segment &s, const Rational &t) {
    if (s.size() == 2)
        return {interpolate(s[0], s[1], t), {s[1].x - s[0].x, s[1].y - s[0].y}};
    const Point a = interpolate(s[0], s[1], t), b = interpolate(s[1], s[2], t);
    return {interpolate(a, b, t), {2 * (b.x - a.x), 2 * (b.y - a.y)}};
}

Moments integrate(const Contour &contour, std::size_t control_count) {
    // Green's theorem gives A = integral x dy, Mx = integral x^2 dy / 2,
    // My = -integral y^2 dx / 2. The integrands have degree at most five on
    // the lines and quadratics in this file, so Boole's rule is exact.
    constexpr std::array weights{7, 32, 12, 32, 7};
    Moments result;
    for (std::size_t i = 0; i < contour.size(); ++i) {
        const auto &segment = contour[i];
        const auto &next = contour[(i + 1) % contour.size()];
        require(segment.size() == control_count, "unexpected contour degree");
        require(!next.empty() && segment.back() == next.front(), "open contour");
        for (std::size_t k = 0; k < weights.size(); ++k) {
            const auto [p, v] = evaluate(segment, Rational(k, 4));
            const Rational weight(weights[k], 90);
            result.area += weight * p.x * v.y;
            result.x += weight * p.x * p.x * v.y / 2;
            result.y -= weight * p.y * p.y * v.x / 2;
        }
    }
    return result;
}

Moments exact_fill(const Outline &outline) {
    // For this pinned glyph, contour 0 is the counter inside contour 1.
    // The two dots are disjoint from the body and each other. The outer
    // contour and both dots run clockwise, the counter counterclockwise.
    const std::array<Rational, 4> signed_areas{Rational(2849039, 3), Rational(-6941557, 4),
                                               -41209, -41209};
    require(outline.contours.size() == signed_areas.size(), "unexpected contour count");
    Moments fill;
    for (std::size_t i = 0; i < signed_areas.size(); ++i) {
        const bool body = i < 2;
        const auto &contour = outline.contours[i];
        require(contour.size() == (body ? 8u : 4u), "unexpected contour length");
        const auto signed_value = integrate(contour, body ? 3 : 2);
        require(signed_value.area == signed_areas[i], "unexpected signed contour area");
        fill.area -= signed_value.area;
        fill.x -= signed_value.x;
        fill.y -= signed_value.y;
    }
    require(fill.area == Rational(10417531, 12) && fill.x == Rational(83963751221LL, 120) &&
            fill.y == Rational(29256087891LL, 40), "unexpected exact glyph moments");
    return fill;
}

bool contains(const MeasureInterval &interval, const Rational &value) {
    return interval.lower <= value && value <= interval.upper;
}

void check_measure(const Outline &outline, const Moments &exact, unsigned depth) {
    Outline empty;
    empty.units_per_em = outline.units_per_em;
    empty.frame = outline.frame;
    MeasureLimits limits;
    limits.max_depth = depth;
    limits.curve_depth = 2;
    const auto result = measure_regions(outline, empty, limits);
    require(result.certificate.has_value(), "missing glyph measure certificate");
    const auto &cert = *result.certificate;
    const std::array<Rational, 4> box{115, -29, 1497, 1870};
    require(cert.box == box, "unexpected glyph control bounds");
    const auto &r = cert.regions[static_cast<std::size_t>(RegionOp::left)];
    require(contains(r.area, exact.area) && contains(r.moment_x, exact.x) &&
            contains(r.moment_y, exact.y), "interval excludes an exact glyph integral");
    if (depth == 0) {
        require(r.area.lower == 0 && !r.centroid_x && !r.centroid_y,
                "unexpected centroid at zero area lower bound");
        return;
    }
    require(r.area.lower > 0 && r.centroid_x && r.centroid_y, "missing refined centroid");
    require(contains(*r.centroid_x, exact.x / exact.area) &&
            contains(*r.centroid_y, exact.y / exact.area), "interval excludes exact centroid");
    require(r.centroid_x->lower >= box[0] && r.centroid_x->upper <= box[2] &&
            r.centroid_y->lower >= box[1] && r.centroid_y->upper <= box[3],
            "centroid interval extends beyond the glyph bounds");
}
}

int main(int argc, char **argv) try {
    require(argc == 2, "expected DejaVuSans-2.35.ttf");
    const Font font{std::filesystem::path(argv[1])};
    constexpr std::string_view digest = "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22";
    require(font.sha256() == digest, "unexpected font hash");
    const auto outline = font.outline(152);
    require(outline.units_per_em == 2048, "unexpected units per em");
    const auto exact = exact_fill(outline);
    for (unsigned depth : {0u, 4u, 6u})
        check_measure(outline, exact, depth);
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
