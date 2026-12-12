#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <vector>

int main(int argc, char **argv) {
    using namespace glyphometry;
    if (argc != 2) {
        std::cerr << "usage: area-benchmark font.ttf\n";
        return 2;
    }
    const Font font(argv[1]);
    std::vector<Outline> glyphs;
    glyphs.reserve(font.glyph_count());
    Rational expected = 0;
    for (std::size_t i = 0; i < font.glyph_count(); ++i) {
        const auto &glyph = glyphs.emplace_back(font.outline(static_cast<GlyphId>(i)));
        const auto reference = winding_moments(glyph).area;
        if (signed_area(glyph) != reference) {
            std::cerr << "area mismatch at glyph " << i << '\n';
            return 1;
        }
        expected += reference;
    }

    using Clock = std::chrono::steady_clock;
    std::array<double, 5> times{};
    for (auto &elapsed : times) {
        const auto start = Clock::now();
        Rational total = 0;
        for (const auto &glyph : glyphs)
            total += signed_area(glyph);
        elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (total != expected)
            return 1;
        std::cout << "pass_ms " << elapsed << '\n';
    }
    std::sort(times.begin(), times.end());
    std::cout << "glyphs " << glyphs.size() << "\nsigned_area_sum " << expected
              << "\nmedian_ms " << times[times.size() / 2] << '\n';
}
