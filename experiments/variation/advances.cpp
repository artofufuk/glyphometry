#include "../reader/freetype_outline.hpp"
#include <glyphometry/variable.hpp>
#include FT_ADVANCES_H
#include FT_MULTIPLE_MASTERS_H

#ifdef GLYPHOMETRY_HAVE_HARFBUZZ
#include <hb-ot.h>
#endif

#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;

struct Errors {
    std::size_t over_half{}, worst_sample{};
    unsigned worst_gid{};
    Rational maximum{};

    void add(const Rational &expected, long measured, std::size_t sample, unsigned gid) {
        const Rational error = abs(expected - measured);
        over_half += 2 * error > 1;
        if (error > maximum) {
            maximum = error;
            worst_sample = sample;
            worst_gid = gid;
        }
    }

    void print(std::string_view engine) const {
        std::cout << " " << engine << "_over_half=" << over_half << " " << engine << "_max_error=" << maximum;
        if (maximum != 0)
            std::cout << " " << engine << "_sample=" << worst_sample << " " << engine << "_gid=" << worst_gid;
    }
};

// Rotate post-avar 2.14 coordinates across axes in fvar order. An axis
// whose default coincides with one endpoint has no range on that side.
constexpr std::array<int, 6> grid{0, 16384, -16384, 8192, -8192, 3936};

bool compare(const Library &lib, const char *path) {
    const VariableFont font(path);
    const Face ref(lib, path);
    const auto &axes = font.space().axes();
    const auto count = static_cast<unsigned>(axes.size());
    const auto glyphs = font.font().glyph_count();
    FT_MM_Var *raw = nullptr;
    checked(FT_Get_MM_Var(ref.face, &raw), "FT_Get_MM_Var");
    const auto release = [&](FT_MM_Var *p) { FT_Done_MM_Var(lib.lib, p); };
    const std::unique_ptr<FT_MM_Var, decltype(release)> meta(raw, release);
    if (ref.face->units_per_EM != font.font().units_per_em() ||
        static_cast<std::size_t>(ref.face->num_glyphs) != glyphs || meta->num_axis != count)
        throw std::runtime_error("FreeType font metadata mismatch");
    Errors ft;

#ifdef GLYPHOMETRY_HAVE_HARFBUZZ
    const std::unique_ptr<hb_blob_t, decltype(&hb_blob_destroy)> blob(hb_blob_create_from_file_or_fail(path),
                                                                     hb_blob_destroy);
    if (!blob)
        throw std::runtime_error("Cannot open font with HarfBuzz");
    const std::unique_ptr<hb_face_t, decltype(&hb_face_destroy)> face(hb_face_create(blob.get(), 0), hb_face_destroy);
    if (hb_face_get_upem(face.get()) != font.font().units_per_em() || hb_face_get_glyph_count(face.get()) != glyphs ||
        hb_ot_var_get_axis_count(face.get()) != count)
        throw std::runtime_error("HarfBuzz font metadata mismatch");
    const std::unique_ptr<hb_font_t, decltype(&hb_font_destroy)> hb(hb_font_create(face.get()), hb_font_destroy);
    hb_ot_font_set_funcs(hb.get());
    std::vector<int> coords(count);
    Errors shaping;
#endif

    std::vector<Rational> position(count);
    std::vector<FT_Fixed> blend(count);
    std::size_t fractional = 0;
    for (std::size_t sample = 0; sample < grid.size(); ++sample) {
        for (std::size_t i = 0; i < axes.size(); ++i) {
            const auto &a = axes[i];
            int t = grid[(sample + i) % grid.size()];
            if ((t < 0 && a.minimum == a.default_value) || (t > 0 && a.maximum == a.default_value))
                t = 0;
            position[i] = Rational(t, 16384);
            blend[i] = 4 * t;
#ifdef GLYPHOMETRY_HAVE_HARFBUZZ
            coords[i] = t;
#endif
        }
        checked(FT_Set_Var_Blend_Coordinates(ref.face, count, blend.data()), "FT_Set_Var_Blend_Coordinates");
#ifdef GLYPHOMETRY_HAVE_HARFBUZZ
        hb_font_set_var_coords_normalized(hb.get(), coords.data(), count);
#endif
        for (unsigned gid = 0; gid < glyphs; ++gid) {
            const auto expected = font.advance_at(static_cast<GlyphId>(gid), position);
            fractional += denominator(expected) != 1;
            // Query the layout advance directly. A composite's loaded
            // outline may instead inherit a component's USE_MY_METRICS.
            FT_Fixed advance = 0;
            checked(FT_Get_Advance(ref.face, gid, flags, &advance), "FT_Get_Advance");
            ft.add(expected, advance, sample, gid);
#ifdef GLYPHOMETRY_HAVE_HARFBUZZ
            shaping.add(expected, hb_font_get_glyph_h_advance(hb.get(), gid), sample, gid);
#endif
        }
    }
    std::cout << "font=" << path << " axes=" << count << " glyphs=" << glyphs
              << " samples=" << glyphs * grid.size() << " fractional=" << fractional;
    ft.print("freetype");
    bool passed = ft.over_half == 0;
#ifdef GLYPHOMETRY_HAVE_HARFBUZZ
    shaping.print("harfbuzz");
    passed = passed && shaping.over_half == 0;
#endif
    std::cout << '\n';
    return passed;
}
} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        std::cerr << "usage: glyphometry-variable-advances FONT [FONT ...]\n";
        return 2;
    }
    try {
        const Library lib;
        int major, minor, patch;
        FT_Library_Version(lib.lib, &major, &minor, &patch);
        std::cout << "FreeType " << major << '.' << minor << '.' << patch;
#ifdef GLYPHOMETRY_HAVE_HARFBUZZ
        std::cout << " HarfBuzz " << hb_version_string();
#endif
        std::cout << '\n';
        bool passed = true;
        for (int i = 1; i < argc; ++i)
            passed &= compare(lib, argv[i]);
        return passed ? 0 : 1;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
