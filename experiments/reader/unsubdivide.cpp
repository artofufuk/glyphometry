#include <algorithm>
#include <array>
#include <filesystem>
#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/unsubdivide.hpp>
#include <iostream>
#include <stdexcept>
namespace {
using namespace glyphometry;
// Recreate a restricted curve using endpoint values and derivatives,
// independently of the de Casteljau subdivision used by the solver.
Segment hermite(const Segment &original, const Rational &lo, const Rational &hi) {
    Segment s = original;
    s.front() = evaluate(original, lo);
    s.back() = evaluate(original, hi);
    const Rational h = (hi - lo) / Rational(original.size() - 1);
    if (s.size() > 2) {
        const auto u = tangent(original, lo);
        s[1] = {s.front().x + h * u.x, s.front().y + h * u.y};
    }
    if (s.size() == 4) {
        const auto v = tangent(original, hi);
        s[2] = {s.back().x - h * v.x, s.back().y - h * v.y};
    }
    return s;
}
void run(const std::filesystem::path &p) {
    const Font font(p);
    unsigned tested = 0, rotations = 0;
    std::array<unsigned, 5> by{};
    for (std::size_t gid = 0; gid < font.glyph_count(); ++gid) {
        auto original = font.outline(static_cast<GlyphId>(gid));
        if (original.contours.empty())
            continue;
        const auto c = gid % original.contours.size();
        auto &contour = original.contours[c];
        const auto index = (gid / 3) % contour.size();
        if (std::all_of(contour[index].begin(), contour[index].end(),
                        [&](const Point &p) { return p == contour[index][0]; }))
            continue;
        const auto t = Rational(1 + gid % 18, 19);
        bool wrap = gid % 2 == 0;
        auto k = index;
        if (wrap) {
            ++rotations;
            std::rotate(contour.begin(), contour.begin() + index + 1, contour.end());
            k = contour.size() - 1;
        }
        ++by[contour[k].size()];
        const std::array expected{original, transformed(original, {2, Rational(1, 3), Rational(-1, 4), 1, 17, -5})};
        auto input = expected;
        for (auto &o : input) {
            auto &path = o.contours[c];
            const auto segment = path[k];
            path[k] = hermite(segment, 0, t);
            auto right = hermite(segment, t, 1);
            path.insert(wrap ? path.begin() : path.begin() + k + 1, std::move(right));
        }
        const auto result = unsubdivide(input, c, wrap ? 0 : k + 1);
        if (result.parameter != t || result.masters.size() != 2 ||
            result.masters[0].contours != expected[0].contours ||
            result.masters[1].contours != expected[1].contours)
            throw std::runtime_error(p.filename().string() + " gid " + std::to_string(gid));
        ++tested;
    }
    std::cout << p.filename().string() << " glyphs=" << font.glyph_count() << " pairs=" << tested
              << " wraps=" << rotations << " lines=" << by[2] << " quadratics=" << by[3] << " cubics=" << by[4]
              << std::endl;
}
} // namespace
int main(int argc, char **argv) try {
    if (argc < 2) {
        std::cerr << "usage: reader_unsubdivide static-font ...\n";
        return 2;
    }
    for (int i = 1; i < argc; ++i)
        run(argv[i]);
} catch (const std::exception &e) {
    std::cerr << e.what() << std::endl;
    return 1;
}
