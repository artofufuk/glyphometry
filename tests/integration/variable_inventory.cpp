#include <glyphometry/deviation.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;

void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

Point blend(const Point &a, const Point &b, const Rational &t) {
    return {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
}

// Evaluate each drawing separately with de Casteljau. No polynomial
// conversion or stationary point machinery from the deviation solver.
Point at(const Segment &s, const Rational &t) {
    const Point left = blend(s[0], s[1], t);
    return s.size() == 2 ? left : blend(left, blend(s[1], s.at(2), t), t);
}

Rational squared(const Point &a, const Point &b) {
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
}

void inventory(const VariableFont &font) {
    require(font.font().glyph_count() == 1071, "unexpected Raleway revision");
    const Rational knot(3277, 8192);
    DeviationOptions options;
    options.ranges = {{0, 0, 1}};
    options.threshold = 1;
    std::size_t observations = 0, above = 0, reversed = 0, matches = 0;
    for (std::size_t i = 0; i < font.font().glyph_count(); ++i) {
        const auto id = static_cast<GlyphId>(i);
        const auto program = font.glyph(id);
        const auto report = interpolation_deviation(program, options).report.value();
        above += report.relation == DeviationRelation::above;
        const auto light = font.outline(id, {{"wght", 100}});
        const auto dark = font.outline(id, {{"wght", 900}});
        const auto middle = font.outline(id, {{"wght", 500}});
        Rational controls = 0;
        for (std::size_t c = 0; c < middle.contours.size(); ++c) {
            for (std::size_t j = 0; j < middle.contours[c].size(); ++j) {
                const auto &a = light.contours.at(c).at(j), &b = dark.contours.at(c).at(j);
                const auto &m = middle.contours[c][j];
                for (std::size_t k = 0; k < m.size(); ++k)
                    controls = std::max(controls, squared(m[k], blend(a.at(k), b.at(k), knot)));
                for (int step = 0; step <= 4; ++step) {
                    const Rational t(step, 4);
                    const auto distance = squared(at(m, t), blend(at(a, t), at(b, t), knot));
                    require(distance <= report.peak_squared.upper, "curve upper bound missed a sample");
                    if (distance > 1)
                        require(report.relation == DeviationRelation::above, "crossing omitted");
                    ++observations;
                }
            }
        }
        require(controls == report.control_squared, "control bound differs from direct comparison");
        if (report.location) {
            const auto &p = *report.location;
            require(p.normalized.at(0) == knot, "unexpected witness axis");
            const auto t = (p.parameter.lower + p.parameter.upper) / 2;
            const auto sample = [&](const Outline &o) { return at(o.contours.at(p.contour).at(p.segment), t); };
            const auto distance = squared(sample(middle), blend(sample(light), sample(dark), knot));
            require(distance + Rational(1, 1 << 20) >= report.peak_squared.lower, "missing lower witness");
        }

        // The endpoints and intermediate master are independent of
        // the fitted profile. Check solutions at their exact user coordinates.
        const auto x = font.advance(id, {{"wght", 100}});
        const auto y = font.advance(id, {{"wght", 500}});
        const auto z = font.advance(id, {{"wght", 900}});
        const Rational target = (x + y + z) / 3;
        const auto fit = font.fit_advances(std::array{id}, {"wght", {100, 900}, {target, target}, {}}).fit.value();
        require(fit.extent == MeasureInterval{std::min({x, y, z}), std::max({x, y, z})}, "missed advance extreme");
        reversed += y < std::min(x, z) || y > std::max(x, z);
        require(!fit.solutions.empty(), "mean must be attained");
        for (const auto &[lo, hi] : fit.solutions) {
            require(font.advance(id, {{"wght", lo}}) == target && font.advance(id, {{"wght", hi}}) == target,
                    "advance inverse failed");
            ++matches;
        }
    }
    require(above == 985, "unexpected Raleway inventory");
    for (const auto &[id, tick] : {std::pair{662, 6555}, std::pair{762, 6559}}) {
        const auto program = font.glyph(static_cast<GlyphId>(id));
        const auto sampled = sampled_deviation(program, options, {OutlinePrecision::fixed_26_6}).report.value();
        const auto full = lattice_deviation(FixedGlyph(program), {0, 0, 16384, {}, 1}).report.value();
        require(sampled.relation == DeviationRelation::below && full.relation == DeviationRelation::above &&
                full.location && full.location->normalized[0] == Rational(tick, 16384),
                "missing between-knot crossing");
    }
    std::cout << "samples=" << observations << " above=" << above << " nonmonotone=" << reversed
              << " advance_intervals=" << matches << '\n';
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    try {
        inventory(glyphometry::VariableFont(argv[1]));
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
