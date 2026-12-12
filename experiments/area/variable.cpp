#include "../reader/freetype_outline.hpp"
#include <glyphometry/area_verifier.hpp>
#include FT_MULTIPLE_MASTERS_H

#include <iostream>
#include <memory>

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;

void select_corner(const Library &library, const Face &face, bool bold, bool wide) {
    FT_MM_Var *raw = nullptr;
    checked(FT_Get_MM_Var(face.face, &raw), "FT_Get_MM_Var");
    const auto release = [&](FT_MM_Var *p) { FT_Done_MM_Var(library.lib, p); };
    const std::unique_ptr<FT_MM_Var, decltype(release)> axes(raw, release);
    std::vector<FT_Fixed> location;
    bool weight = false, width = false;
    for (FT_UInt i = 0; i < axes->num_axis; ++i) {
        const auto &axis = axes->axis[i];
        auto value = axis.def;
        if (axis.tag == FT_MAKE_TAG('w', 'g', 'h', 't')) {
            weight = axis.maximum > axis.def;
            value = bold ? axis.maximum : axis.def;
        } else if (axis.tag == FT_MAKE_TAG('w', 'd', 't', 'h')) {
            width = axis.minimum < axis.def;
            value = wide ? axis.def : axis.minimum;
        }
        location.push_back(value);
    }
    if (!weight || !width)
        throw std::runtime_error("Need weight above default and width below default");
    checked(FT_Set_Var_Design_Coordinates(face.face, axes->num_axis, location.data()), "set design coordinates");
}

struct Inventory {
    std::size_t verified{}, empty{}, incompatible{}, contours{}, zero_levels{}, beyond_corners{};

    void add(AreaCell cell, FT_UInt gid) {
        const auto result = area_model(cell);
        if (result.stop_reason == StopReason::incompatible_masters) {
            ++incompatible;
            return;
        }
        if (!result.model)
            throw std::runtime_error("Area model failed at glyph " + std::to_string(gid));
        const auto &model = *result.model;
        const auto verdict = verification::verify_area_model(cell, model);
        if (!verdict.accepted)
            throw std::runtime_error(verdict.reason + " at glyph " + std::to_string(gid));
        ++verified;
        empty += model.contours.empty();
        for (std::size_t i = 0; i < model.contours.size(); ++i) {
            ++contours;
            const auto &f = model.contours[i];
            zero_levels += f.locate(0, 0).location.has_value();
            const auto &c = f.coefficients;
            const auto [lo, hi] = std::minmax({c[0][0], c[0][2], c[2][0], c[2][2]});
            const auto bounds = f.extrema(32);
            if (bounds.minimum.upper < lo || bounds.maximum.lower > hi) {
                if (beyond_corners < 5)
                    std::cout << "gid=" << gid << " contour=" << i << " corners=[" << lo << ',' << hi
                              << "] min=[" << bounds.minimum.lower << ',' << bounds.minimum.upper
                              << "] max=[" << bounds.maximum.lower << ',' << bounds.maximum.upper << "]\n";
                ++beyond_corners;
            } else if (bounds.minimum.lower < lo || bounds.maximum.upper > hi) {
                throw std::runtime_error("Unresolved corner range at glyph " + std::to_string(gid));
            }
        }
    }
};
} // namespace

int main(int argc, char **argv) {
    if (argc != 2) {
        std::cerr << "usage: glyphometry-area-inventory variable-font.ttf\n";
        return 2;
    }
    try {
        const Library library;
        const Face a(library, argv[1]), b(library, argv[1]), c(library, argv[1]), d(library, argv[1]);
        select_corner(library, a, false, false);
        select_corner(library, b, true, false);
        select_corner(library, c, false, true);
        select_corner(library, d, true, true);
        int major, minor, patch;
        FT_Library_Version(library.lib, &major, &minor, &patch);
        std::cout << "FreeType " << major << '.' << minor << '.' << patch << '\n';
        Inventory stats;
        for (FT_Long gid = 0; gid < a.face->num_glyphs; ++gid) {
            const auto id = static_cast<FT_UInt>(gid);
            stats.add({read_outline(a, id), read_outline(b, id), read_outline(c, id), read_outline(d, id)}, id);
        }
        std::cout << "glyphs=" << a.face->num_glyphs << " verified=" << stats.verified
                  << " empty=" << stats.empty << " incompatible=" << stats.incompatible
                  << " contours=" << stats.contours << " reaching_zero=" << stats.zero_levels
                  << " beyond_corners=" << stats.beyond_corners << '\n';
        return stats.verified == stats.empty;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
