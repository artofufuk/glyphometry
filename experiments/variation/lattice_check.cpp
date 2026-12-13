#include "../reader/freetype_outline.hpp"
#include <glyphometry/variable.hpp>
#include FT_MULTIPLE_MASTERS_H

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;
using Ticks = std::vector<std::int16_t>;

struct Counts {
    std::uint64_t instances{}, points{}, differences{};
};

void check(const FixedGlyph &glyph, FT_Face face, const Ticks &ticks, Counts &counts) {
    std::vector<FixedPoint> output(glyph.point_count());
    glyph.evaluate(ticks, output);
    std::vector<FT_Fixed> coords(ticks.begin(), ticks.end());
    for (auto &v : coords)
        v *= 4;
    checked(FT_Set_Var_Blend_Coordinates(face, static_cast<FT_UInt>(coords.size()), coords.data()), "set blend");
    checked(FT_Load_Glyph(face, glyph.glyph_id(), FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING | FT_LOAD_IGNORE_TRANSFORM),
            "load outline");
    const auto &shape = face->glyph->outline;
    if (face->glyph->format != FT_GLYPH_FORMAT_OUTLINE ||
        output.size() != static_cast<std::size_t>(shape.n_points) ||
        glyph.ends().size() != static_cast<std::size_t>(shape.n_contours))
        throw std::runtime_error("point or contour inventory differs at gid " + std::to_string(glyph.glyph_id()));
    for (std::size_t i = 0; i < glyph.ends().size(); ++i)
        if (glyph.ends()[i] != static_cast<unsigned>(shape.contours[i]))
            throw std::runtime_error("contour endpoint differs");
    for (std::size_t i = 0; i < output.size(); ++i) {
        const auto &p = shape.points[i];
        if (output[i].x != p.x || output[i].y != p.y || (glyph.flags()[i] & 1) != FT_CURVE_TAG(shape.tags[i])) {
            if (counts.differences++ < 3) {
                std::cerr << "gid=" << glyph.glyph_id() << " scale=" << glyph.scale() << " ticks=";
                for (auto v : ticks)
                    std::cerr << v << ',';
                std::cerr << " point=" << i << " expected=" << p.x << ',' << p.y
                          << " got=" << output[i].x << ',' << output[i].y << '\n';
            }
        }
    }
    ++counts.instances;
    counts.points += output.size();
}

std::vector<Ticks> probes(const std::vector<VariationAxis> &axes) {
    constexpr std::array<int, 9> magnitudes{0, 1, 257, 5861, 8191, 8817, 12013, 16383, 16384};
    std::vector<Ticks> result;
    for (int sign : {1, -1}) {
        for (std::size_t i = 0; i < magnitudes.size(); ++i) {
            Ticks p;
            for (std::size_t j = 0; j < axes.size(); ++j) {
                const auto &a = axes[j];
                const int side = a.minimum == a.default_value ? 1 : a.maximum == a.default_value ? -1 : sign;
                const int x = magnitudes[(i + j * 3) % magnitudes.size()];
                p.push_back(static_cast<std::int16_t>(a.minimum == a.maximum ? 0 : side * x));
            }
            if (std::find(result.begin(), result.end(), p) == result.end())
                result.push_back(std::move(p));
        }
    }
    return result;
}

void print(std::string_view name, Counts counts) {
    std::cout << ' ' << name << "_instances=" << counts.instances << ' ' << name << "_points=" << counts.points
              << ' ' << name << "_differences=" << counts.differences;
}

bool run(const Path &path) {
    const Library library;
    const Face ref(library, path);
    const VariableFont font(path);
    const auto &axes = font.space().axes();
    const auto positions = probes(axes);
    const auto count = font.font().glyph_count();
    if (count != static_cast<std::size_t>(ref.face->num_glyphs) || font.font().units_per_em() != ref.face->units_per_EM)
        throw std::runtime_error("font inventory mismatch");
    const auto weight = std::find_if(axes.begin(), axes.end(), [](const auto &a) { return a.tag == "wght"; });
    if (weight == axes.end())
        throw std::runtime_error("missing weight axis");
    const auto index = static_cast<std::size_t>(weight - axes.begin());
    // The Latin drawings in several script-specific families coincide.
    // Also sweep a representative letter from each available script.
    constexpr std::array<char32_t, 10> letters{
        U'a', U'ب', U'ա', U'ক', U'क', U'ሀ', U'ა', U'א', U'க', U'ก'};
    std::vector<GlyphId> selection;
    for (auto cp : letters) {
        const auto gid = FT_Get_Char_Index(ref.face, cp);
        if (gid && std::find(selection.begin(), selection.end(), gid) == selection.end())
            selection.push_back(static_cast<GlyphId>(gid));
    }
    if (selection.empty())
        throw std::runtime_error("missing representative letters");
    Counts inventory, sweep;
    for (const auto scale : {1u, 16u}) {
        checked(FT_Set_Pixel_Sizes(ref.face, 0, scale * ref.face->units_per_EM), "set ppem");
        for (std::size_t i = 0; i < count; ++i) {
            const auto glyph = font.fixed_glyph(static_cast<GlyphId>(i), scale);
            for (const auto &position : positions)
                check(glyph, ref.face, position, inventory);
        }
        const int first = weight->minimum < weight->default_value ? -16384 : 0;
        const int last = weight->maximum > weight->default_value ? 16384 : 0;
        for (const auto gid : selection) {
            const auto selected = font.fixed_glyph(gid, scale);
            auto position = positions.at(4);
            for (int k = first; k <= last; ++k) {
                position[index] = static_cast<std::int16_t>(k);
                check(selected, ref.face, position, sweep);
            }
        }
    }
    int major{}, minor{}, patch{};
    FT_Library_Version(library.lib, &major, &minor, &patch);
    std::cout << "font=" << path.stem().string() << " FreeType=" << major << '.' << minor << '.' << patch
              << " glyphs=" << count << " probes=" << positions.size() << " sweep_gids=";
    for (std::size_t i = 0; i < selection.size(); ++i)
        std::cout << (i ? "," : "") << selection[i];
    print("inventory", inventory);
    print("sweep", sweep);
    std::cout << '\n';
    return !inventory.differences && !sweep.differences;
}
} // namespace

int main(int argc, char **argv) try {
    if (argc != 2)
        throw std::invalid_argument("expected one variable font");
    return run(argv[1]) ? 0 : 1;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
