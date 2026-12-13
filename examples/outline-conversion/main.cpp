// Count the points needed by a simple TrueType outline after rounding.
#include <glyphometry/font.hpp>
#include <glyphometry/truetype_plan.hpp>

#include <array>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
void inspect(const std::filesystem::path &path) {
    using namespace glyphometry;
    const Font font(path);
    std::size_t segments = 0, cubics = 0, stored = 0, implied = 0, empty = 0;
    for (std::size_t gid = 0; gid < font.glyph_count(); ++gid) {
        const std::array source{font.outline(static_cast<GlyphId>(gid))};
        if (source.front().contours.empty()) {
            ++empty;
            continue;
        }
        for (const auto &contour : source.front().contours)
            for (const auto &s : contour)
                cubics += s.size() == 4;
        // Leave room for a rounding error of at most sqrt(2)/2.
        const auto curves = quadratic_plan(source, Rational(1, 4));
        if (!curves.plan)
            throw std::runtime_error("Cannot reduce glyph " + std::to_string(gid));
        const auto points = truetype_plan(source, *curves.plan, 1);
        if (!points.plan)
            throw std::runtime_error("Cannot place points for glyph " + std::to_string(gid));
        segments += curves.stats.certificate_pieces;
        stored += points.plan->stored_points;
        implied += points.plan->implied_points;
    }
    std::cout << path.filename().string() << " glyphs=" << font.glyph_count() << " empty=" << empty
              << " cubics=" << cubics << " segments=" << segments << " stored=" << stored
              << " implied=" << implied << '\n';
}
} // namespace

int main(int argc, char **argv) try {
    if (argc < 2) {
        std::cerr << "usage: outline_conversion static-font ...\n";
        return 2;
    }
    for (int i = 1; i < argc; ++i)
        inspect(argv[i]);
    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
