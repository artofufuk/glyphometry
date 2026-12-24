// Shaper: runs through real fonts compared with HarfBuzz 11 (uharfbuzz
// 0.57, default features, Latin, English), the lookups a plan selects, and
// damaged or missing tables that must be rejected or ignored cleanly.
#include <glyphometry/font.hpp>
#include <glyphometry/shaper.hpp>

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace glyphometry;

void check(bool ok, const std::string &why) {
    if (!ok) throw std::runtime_error(why);
}

std::string show(const std::vector<ShapedGlyph> &run) {
    std::string out;
    for (const auto &g : run)
        out += "{" + std::to_string(g.glyph) + ", " + std::to_string(g.cluster) + ", " + std::to_string(g.x_advance) +
               ", " + std::to_string(g.y_advance) + ", " + std::to_string(g.x_offset) + ", " +
               std::to_string(g.y_offset) + "} ";
    return out;
}

void expect(const std::filesystem::path &font, std::u32string_view text, const std::vector<ShapedGlyph> &want) {
    const Shaper shaper{FontFace{font}};
    ShapeOptions options;
    options.script = "latn";
    options.language = "ENG ";
    const auto got = shaper.shape(text, options);
    check(got == want, font.filename().string() + ": got " + show(got) + "want " + show(want));
}

} // namespace

int main(int argc, char **argv) try {
    check(argc == 4, "usage: shaper_test DejaVuSans.ttf Raleway.ttf Atkinson.ttf");
    const std::filesystem::path dejavu = argv[1], raleway = argv[2], atkinson = argv[3];

    // Ligature over three characters (cluster 1), marks stacked on x with
    // their advances zeroed and their clusters merged into the base's.
    expect(dejavu, U"office AV x\u0302\u0302",
           {{82, 0, 1253, 0, 0, 0}, {5041, 1, 1980, 0, 0, 0}, {70, 4, 1126, 0, 0, 0}, {72, 5, 1260, 0, 0, 0},
            {3, 6, 651, 0, 0, 0}, {36, 7, 1270, 0, 0, 0}, {57, 8, 1401, 0, 0, 0}, {3, 9, 651, 0, 0, 0},
            {91, 10, 1212, 0, 0, 0}, {691, 10, 0, 0, -90, 0}, {691, 10, 0, 0, -90, 0}});
    // Pair kerning and a three-glyph ligature.
    expect(raleway, U"Tay ffi",
           {{175, 0, 490, 0, 0, 0}, {229, 1, 511, 0, 0, 0}, {444, 2, 509, 0, 0, 0}, {901, 3, 261, 0, 0, 0},
            {471, 4, 659, 0, 0, 0}});
    expect(atkinson, U"Wa 1/2",
           {{37, 0, 812, 0, 0, 0}, {41, 1, 526, 0, 0, 0}, {3, 2, 280, 0, 0, 0}, {6, 3, 402, 0, 0, 0},
            {134, 4, 377, 0, 0, 0}, {7, 5, 549, 0, 0, 0}});

    // Without features nothing is substituted or positioned beyond hmtx.
    {
        const Shaper shaper{FontFace{dejavu}};
        ShapeOptions none;
        none.features.clear();
        const auto run = shaper.shape(U"ffi", none);
        check(run.size() == 3, "ffi without liga must stay three glyphs");
        check(shaper.plan(ShapeOptions{}).size() > shaper.plan(none).size(), "default features select lookups");
    }

    // A font without layout tables shapes to its cmap and advances.
    {
        Shaper::Tables bare;
        bare.cmap = [](std::uint32_t c) { return std::optional<GlyphId>(static_cast<GlyphId>(c & 0xFF)); };
        bare.advance = [](GlyphId g) { return 100u + g; };
        const auto run = Shaper{bare}.shape(U"AB");
        check(run == std::vector<ShapedGlyph>{{65, 0, 165, 0, 0, 0}, {66, 1, 166, 0, 0, 0}}, "bare tables");
    }

    // Damaged GSUB, GPOS and GDEF: std::runtime_error or a result, never a crash.
    {
        const FontFace face{dejavu};
        const auto gsub = face.table("GSUB").value(), gpos = face.table("GPOS").value(), gdef = face.table("GDEF").value();
        std::mt19937 random{20261224};
        std::size_t rejected = 0, shaped = 0;
        for (int round = 0; round < 300; ++round) {
            std::vector<std::uint8_t> s(gsub.begin(), gsub.end()), p(gpos.begin(), gpos.end()), d(gdef.begin(), gdef.end());
            for (auto *table : {&s, &p, &d}) {
                for (int k = 0; k < 6; ++k) (*table)[random() % table->size()] = static_cast<std::uint8_t>(random());
                if (random() % 8 == 0) table->resize(random() % table->size());
            }
            try {
                Shaper shaper{Shaper::Tables{s, p, d, nullptr, [](GlyphId) { return 600u; }}};
                std::vector<GlyphId> glyphs;
                for (int k = 0; k < 24; ++k) glyphs.push_back(static_cast<GlyphId>(random() % face.glyph_count()));
                (void)shaper.shape_glyphs(glyphs);
                ++shaped;
            } catch (const std::runtime_error &) {
                ++rejected;
            }
        }
        check(rejected > 0 && shaped > 0, "damaged tables: both outcomes expected");
    }

    std::cout << "shaper: ok\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "shaper_test: " << e.what() << '\n';
    return 1;
}
