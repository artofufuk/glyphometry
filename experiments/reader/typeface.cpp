#include "freetype_outline.hpp"
#include <iostream>
#include <memory>
#ifdef GLYPHOMETRY_HAVE_HARFBUZZ
#include <hb-ot.h>
#endif
#ifdef __APPLE__
#include <CoreText/CoreText.h>
#endif

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;

void check(bool ok, const char *what) {
    if (!ok)
        throw std::runtime_error(what);
}
} // namespace

// The expected mapping and advances come from examples/typeface/design.json.
int main(int argc, char **argv) try {
    check(argc == 2, "Expected the generated example font");
    const Font native{Path(argv[1])};
    Library lib;
    Face ft(lib, argv[1]);
    constexpr char16_t letters[] = u" AEFIKLMNOTZ\u0130";
    constexpr unsigned widths[] = {290, 700, 590, 550, 280, 670, 540, 858, 720, 744, 604, 624, 280};
    static_assert(std::size(letters) == std::size(widths) + 1);
    check(native.glyph_count() == std::size(letters) && ft.face->num_glyphs == 14, "Inventory mismatch");
#ifdef GLYPHOMETRY_HAVE_HARFBUZZ
    const auto blob = std::unique_ptr<hb_blob_t, decltype(&hb_blob_destroy)>(hb_blob_create_from_file(argv[1]), hb_blob_destroy);
    const auto face = std::unique_ptr<hb_face_t, decltype(&hb_face_destroy)>(hb_face_create(blob.get(), 0), hb_face_destroy);
    const auto hb = std::unique_ptr<hb_font_t, decltype(&hb_font_destroy)>(hb_font_create(face.get()), hb_font_destroy);
    hb_ot_font_set_funcs(hb.get());
    check(hb_face_get_glyph_count(face.get()) == 14, "HarfBuzz inventory");
#endif
#ifdef __APPLE__
    const auto provider = CGDataProviderCreateWithFilename(argv[1]);
    check(provider, "Core Graphics data provider");
    const auto graphics = CGFontCreateWithDataProvider(provider);
    CGDataProviderRelease(provider);
    check(graphics, "Core Graphics font");
    const auto ct = CTFontCreateWithGraphicsFont(graphics, 1000, nullptr, nullptr);
    CGFontRelease(graphics);
    check(ct && CTFontGetGlyphCount(ct) == 14, "Core Text inventory");
#endif
    for (GlyphId gid = 0; gid < native.glyph_count(); ++gid) {
        check(read_outline(ft, gid).contours == native.outline(gid).contours, "FreeType contour mismatch");
        if (!gid)
            continue;
        const auto cp = letters[gid - 1];
        const auto width = widths[gid - 1];
        check(FT_Get_Char_Index(ft.face, cp) == gid && ft.face->glyph->advance.x == static_cast<FT_Pos>(width),
              "FreeType mapping or advance");
#ifdef GLYPHOMETRY_HAVE_HARFBUZZ
        hb_codepoint_t mapped{};
        check(hb_font_get_nominal_glyph(hb.get(), cp, &mapped) && mapped == gid &&
              hb_font_get_glyph_h_advance(hb.get(), mapped) == static_cast<hb_position_t>(width),
              "HarfBuzz mapping or advance");
#endif
#ifdef __APPLE__
        const UniChar character = cp;
        CGGlyph apple{};
        check(CTFontGetGlyphsForCharacters(ct, &character, &apple, 1) && apple == gid &&
              CTFontGetAdvancesForGlyphs(ct, kCTFontOrientationHorizontal, &apple, nullptr, 1) == width,
              "Core Text mapping or advance");
#endif
    }
#ifdef __APPLE__
    CFRelease(ct);
#endif
    std::cout << "outlines=14 mappings=13 advances=13\n";
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
