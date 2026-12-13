#include "freetype_outline.hpp"
#include "../../tests/fixtures/variable_font.hpp"

#include <glyphometry/variable.hpp>

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;
namespace data = fixtures::variable_data;

// Coefficients in quarters. All five stored coordinates are multiples of four,
// so FreeType's integral transform and an exact rational transform agree.
using Matrix = std::array<int, 4>;
constexpr std::array<Matrix, 9> matrices{{
    {4, 0, 0, 4}, {-4, 0, 0, 4}, {0, -4, 4, 0}, {4, 1, 0, 4}, {2, 0, 0, 2},
    {4, 0, -1, 2}, {-3, 2, 4, -3}, {1, 4, 1, 3}, {4, 2, -1, 4}
}};

bool agrees(const Library& library, int parent, int child, const Matrix& matrix, int options) {
    auto tables = fixtures::variable_tables(fixtures::VariableCase::attached);
    // Replace the last component, keeping the fixture's equal xMin and lsb
    // so the two readers use the same origin for every placement.
    auto& glyf = tables.at("glyf");
    glyf.resize(glyf.size() - 8);
    data::words(glyf, {0x0080 | options, 1});
    if (options & 1)
        data::words(glyf, {parent, child});
    else
        data::words(glyf, {(parent << 8) | child});
    for (int value : matrix) data::words(glyf, {value * 4096});
    data::put32(tables.at("loca"), 12, static_cast<std::uint32_t>(glyf.size()));

    const auto varied = VariableFont(data::sfnt(tables)).outline(2);
    for (auto tag : {"fvar", "gvar", "avar", "STAT"}) tables.erase(tag);
    const auto bytes = data::sfnt(tables);
    const Font font(bytes);
    const Face face(library, bytes);
    const auto expected = read_outline(face, 2);
    return face.face->glyph->outline.n_points == 10 &&
           expected.contours == varied.contours &&
           expected.contours == font.outline(2).contours &&
           expected.contours == font.sourced_outline(2).outline.contours;
}
} // namespace

int main() try {
    const Library library;
    unsigned cases = 0;
    // Both on-curve and off-curve anchors, both index widths and every valid
    // offset scaling flag combination. Offset scaling must not move an anchor.
    for (const auto& matrix : matrices)
        for (int options : {0, 1, 0x0800, 0x0801, 0x1000, 0x1001})
            for (int parent = 0; parent < 5; ++parent)
                for (int child = 0; child < 5; ++child) {
                    if (!agrees(library, parent, child, matrix, options)) {
                        std::cerr << "Mismatch parent=" << parent << " child=" << child
                                  << " options=" << options << " matrix in quarters=";
                        for (int value : matrix) std::cerr << ' ' << value;
                        std::cerr << '\n';
                        return 1;
                    }
                    ++cases;
                }
    std::cout << "generated=" << cases << " stored=" << cases * 10 << " mismatches=0\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
