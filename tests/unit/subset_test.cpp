// Subsets of fonts: the glyphs that come along, equal outlines, advances and
// shaped text, and a second subset of a subset.
#include <glyphometry/color.hpp>
#include <glyphometry/font.hpp>
#include <glyphometry/shaper.hpp>
#include <glyphometry/subset.hpp>
#include <glyphometry/variable.hpp>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace glyphometry;
using Numbering = SubsetOptions::Numbering;

void check(bool ok, const std::string &why) {
    if (!ok)
        throw std::runtime_error(why);
}

SubsetOptions characters(std::u32string_view text, Numbering numbering = Numbering::keep) {
    SubsetOptions options;
    options.characters.assign(text.begin(), text.end());
    options.numbering = numbering;
    return options;
}

bool has(const std::vector<GlyphId> &glyphs, GlyphId glyph) {
    return std::binary_search(glyphs.begin(), glyphs.end(), glyph);
}

void same_text(const FontFace &font, const FontFace &subset, std::u32string_view text, const AxisLocation &location) {
    check(Shaper(font, location).shape(text) == Shaper(subset, location).shape(text), "shaped text of a subset");
}

void latin_and_arabic(const std::filesystem::path &path) {
    const FontFace face(path);
    const auto subset = subset_font(face, characters(U"office \u0633\u0644\u0627\u0645"));
    const FontFace small(subset.font);
    check(small.glyph_count() == face.glyph_count() && subset.font.size() * 4 < face.standalone().size(), "size");
    same_text(face, small, U"office", {});
    same_text(face, small, U"\u0633\u0644\u0627\u0645", {}); // joined letters come along
    const Font before(face), after(small);
    for (const auto glyph : subset.glyphs)
        check(before.outline(glyph).contours == after.outline(glyph).contours, "outline of a kept glyph");
    const auto dropped = *before.glyph_id(U'Q');
    check(!has(subset.glyphs, dropped) && after.outline(dropped).contours.empty() && !after.glyph_id(U'Q'),
          "a glyph left out");

    // An accented letter needs its base and accent, as components and to shape.
    const auto accented = subset_font(face, characters(U"\u00E9"));
    check(has(accented.glyphs, *before.glyph_id(U'e')), "components of a glyph");
    const auto again = subset_font(FontFace(accented.font), characters(U"\u00E9"));
    check(again.font == accented.font, "a subset of a subset");
}

void variable(const std::filesystem::path &path) {
    const FontFace face(path);
    const AxisLocation bold{{"wght", 700}};
    const auto subset = subset_font(face, characters(U"AVTay"));
    same_text(face, FontFace(subset.font), U"TaVaAy", bold);

    const auto compact = subset_font(face, characters(U"AVTay", Numbering::compact));
    const FontFace small(compact.font);
    check(small.glyph_count() == compact.glyphs.size() && !small.table("GSUB"), "compact numbering");
    const VariableFont before{Font(face)}, after{Font(small)};
    GlyphMetrics metrics(face, bold), small_metrics(small, bold);
    for (std::size_t i = 0; i < compact.glyphs.size(); ++i) {
        const auto glyph = static_cast<GlyphId>(i);
        check(before.outline(compact.glyphs[i], bold).contours == after.outline(glyph, bold).contours &&
                  metrics.advance(compact.glyphs[i]) == small_metrics.advance(glyph),
              "a renumbered glyph");
    }
    check(compact.glyphs.at(*after.font().glyph_id(U'V')) == *before.font().glyph_id(U'V'), "a renumbered character");
}

void postscript(const std::filesystem::path &path) {
    const FontFace face(path);
    const Font before(face);
    for (const auto numbering : {Numbering::keep, Numbering::compact}) {
        const auto subset = subset_font(face, characters(U"\u00C5&g", numbering));
        const Font after(subset.font);
        check(subset.font.size() * (numbering == Numbering::keep ? 3 : 12) < face.standalone().size(), "size");
        for (std::size_t i = 0; i < subset.glyphs.size(); ++i) {
            const auto glyph = numbering == Numbering::keep ? subset.glyphs[i] : static_cast<GlyphId>(i);
            check(before.outline(subset.glyphs[i]).contours == after.outline(glyph).contours &&
                      before.names()[subset.glyphs[i]] == after.names()[glyph],
                  "a CFF glyph");
        }
    }
    auto options = characters(U"A");
    options.glyphs = {1561};
    const auto subset = subset_font(face, options);
    const ColorFont colors{FontFace(subset.font)};
    check(colors.svg(1561) == ColorFont(face).svg(1561) && !colors.describes(1562), "an SVG document that is kept");
}

void rejected(const std::filesystem::path &path) {
    const FontFace face(path);
    const auto refuses = [&](const SubsetOptions &options) {
        try {
            (void)subset_font(face, options);
        } catch (const std::invalid_argument &) {
            return true;
        }
        return false;
    };
    SubsetOptions outside;
    outside.glyphs = {0xFFFF};
    check(refuses(outside) && refuses(characters(U"\U0010FFFD")), "a glyph or character outside the font");
    check(subset_font(face, {}).glyphs == std::vector<GlyphId>{0}, "nothing but .notdef");
}

} // namespace

int main(int argc, char **argv) try {
    check(argc == 4, "usage: subset_test DejaVuSans.ttf Raleway.ttf SourceCodePro.otf");
    latin_and_arabic(argv[1]);
    variable(argv[2]);
    postscript(argv[3]);
    rejected(argv[1]);
    std::cout << "subsets draw, measure and shape like their fonts\n";
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
