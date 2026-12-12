#include "joins.hpp"
#include "../reader/freetype_outline.hpp"
#include <glyphometry/area_verifier.hpp>
#include FT_MULTIPLE_MASTERS_H

#include <iostream>
#include <memory>

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;

// The normalized weight runs from default to maximum. Width runs
// from minimum to default. All other normalized coordinates stay zero.
struct BlendProbe {
    const Face &face;
    FT_UInt count, weight, width;

    std::optional<Outline> operator()(FT_UInt gid, const Rational &u, const Rational &v) const {
        const Rational w = u * 65536, d = (v - 1) * 65536;
        if (denominator(w) != 1 || denominator(d) != 1)
            return std::nullopt;
        std::vector<FT_Fixed> location(count);
        location[weight] = w.convert_to<FT_Fixed>();
        location[width] = d.convert_to<FT_Fixed>();
        checked(FT_Set_Var_Blend_Coordinates(face.face, count, location.data()), "set normalized coordinates");
        return read_outline(face, gid);
    }
};

BlendProbe select_corners(const Library &library, const Face &a, const Face &b, const Face &c, const Face &d,
                          const Face &sample) {
    FT_MM_Var *raw = nullptr;
    checked(FT_Get_MM_Var(a.face, &raw), "FT_Get_MM_Var");
    const auto release = [&](FT_MM_Var *p) { FT_Done_MM_Var(library.lib, p); };
    const std::unique_ptr<FT_MM_Var, decltype(release)> axes(raw, release);
    const auto n = axes->num_axis;
    unsigned weight = n, width = n;
    std::vector<FT_Fixed> location;
    for (FT_UInt i = 0; i < n; ++i) {
        const auto &axis = axes->axis[i];
        if (axis.tag == FT_MAKE_TAG('w', 'g', 'h', 't') && axis.maximum > axis.def)
            weight = i;
        if (axis.tag == FT_MAKE_TAG('w', 'd', 't', 'h') && axis.minimum < axis.def)
            width = i;
        location.push_back(axis.def);
    }
    if (weight == n || width == n)
        throw std::runtime_error("Need weight above default and width below default");
    const auto select = [&](const Face &face, bool bold, bool wide) {
        location[weight] = bold ? axes->axis[weight].maximum : axes->axis[weight].def;
        location[width] = wide ? axes->axis[width].def : axes->axis[width].minimum;
        checked(FT_Set_Var_Design_Coordinates(face.face, n, location.data()), "set design coordinates");
    };
    select(a, false, false);
    select(b, true, false);
    select(c, false, true);
    select(d, true, true);
    return {sample, n, weight, width};
}

struct Inventory {
    JoinInventory joins;
    std::size_t verified{}, empty{}, incompatible{}, contours{}, zero_levels{}, beyond_corners{};

    void add(AreaCell cell, FT_UInt gid, const BlendProbe &probe) {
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
        joins.add(cell, gid, probe);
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
        const Face sample(library, argv[1]);
        const auto probe = select_corners(library, a, b, c, d, sample);
        int major, minor, patch;
        FT_Library_Version(library.lib, &major, &minor, &patch);
        std::cout << "FreeType " << major << '.' << minor << '.' << patch << '\n';
        Inventory stats;
        for (FT_Long gid = 0; gid < a.face->num_glyphs; ++gid) {
            const auto id = static_cast<FT_UInt>(gid);
            stats.add({read_outline(a, id), read_outline(b, id), read_outline(c, id), read_outline(d, id)}, id, probe);
        }
        std::cout << "glyphs=" << a.face->num_glyphs << " verified=" << stats.verified
                  << " empty=" << stats.empty << " incompatible=" << stats.incompatible
                  << " contours=" << stats.contours << " reaching_zero=" << stats.zero_levels
                  << " beyond_corners=" << stats.beyond_corners << '\n';
        stats.joins.print();
        return stats.verified == stats.empty;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
