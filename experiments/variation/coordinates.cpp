#include "../reader/freetype_outline.hpp"
#include <glyphometry/variable.hpp>
#include FT_MULTIPLE_MASTERS_H

#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;

std::size_t check_metadata(const AxisSpace &space, FT_MM_Var &meta) {
    if (!meta.num_axis || meta.num_axis != space.axes().size())
        throw std::runtime_error("Empty or differing axis inventories");
    for (FT_UInt i = 0; i < meta.num_axis; ++i) {
        const auto &a = space.axes()[i];
        const auto &b = meta.axis[i];
        FT_UInt bits{};
        checked(FT_Get_Var_Axis_Flags(&meta, i, &bits), "FT_Get_Var_Axis_Flags");
        if (FT_MAKE_TAG(a.tag[0], a.tag[1], a.tag[2], a.tag[3]) != b.tag || a.name_id != b.strid ||
            a.hidden != ((bits & FT_VAR_AXIS_FLAG_HIDDEN) != 0) || a.minimum * 65536 != b.minimum ||
            a.default_value * 65536 != b.def || a.maximum * 65536 != b.maximum)
            throw std::runtime_error("Axis metadata differ for " + a.tag);
    }

    // FreeType may append a synthetic default. Only compare stored fvar records.
    const auto &names = space.instances();
    const auto stored = names.size() - (!names.empty() && names.back().implicit ? 1U : 0U);
    if (meta.num_namedstyles < stored || meta.num_namedstyles > names.size())
        throw std::runtime_error("Named instance counts differ");
    for (std::size_t j = 0; j < stored; ++j) {
        const auto &a = names[j];
        const auto &b = meta.namedstyle[j];
        if (a.name_id != b.strid || a.postscript_name_id.value_or(0xffffU) != b.psid)
            throw std::runtime_error("Name IDs differ at instance " + std::to_string(j));
        for (FT_UInt i = 0; i < meta.num_axis; ++i)
            if (a.coordinates.at(i) * 65536 != b.coords[i])
                throw std::runtime_error("Coordinates differ at instance " + std::to_string(j));
    }
    return stored;
}

bool compare(const Library &lib, const char *path) {
    const VariableFont font(path);
    const Face ref(lib, path);
    FT_MM_Var *raw = nullptr;
    checked(FT_Get_MM_Var(ref.face, &raw), "FT_Get_MM_Var");
    const auto release = [&](FT_MM_Var *p) { FT_Done_MM_Var(lib.lib, p); };
    const std::unique_ptr<FT_MM_Var, decltype(release)> meta(raw, release);
    const auto &space = font.space();
    const auto stored = check_metadata(space, *meta);
    const auto count = meta->num_axis;
    std::vector<FT_Fixed> design(count), blend(count);
    std::vector<Rational> user(count);
    for (FT_UInt i = 0; i < count; ++i) {
        design[i] = meta->axis[i].def;
        user[i] = space.axes()[i].default_value;
    }

    // Sample each axis with the others at default. Round the independent
    // FreeType input in 16.16 units, including halfway cases toward +infinity.
    constexpr int steps = 1000;
    std::size_t mismatches = 0;
    for (FT_UInt i = 0; i < count; ++i) {
        const auto &a = space.axes()[i];
        const auto &b = meta->axis[i];
        const std::int64_t range = std::int64_t{b.maximum} - b.minimum;
        for (int j = 0; j <= steps; ++j) {
            user[i] = a.minimum + j * (a.maximum - a.minimum) / steps;
            design[i] = static_cast<FT_Fixed>(b.minimum + (range * j + steps / 2) / steps);
            checked(FT_Set_Var_Design_Coordinates(ref.face, count, design.data()), "FT_Set_Var_Design_Coordinates");
            checked(FT_Get_Var_Blend_Coordinates(ref.face, count, blend.data()), "FT_Get_Var_Blend_Coordinates");
            const auto expected = (blend[i] + 2) >> 2;
            const Rational actual = space.normalize_f2dot14(user)[i] * 16384;
            if (actual == expected)
                continue;
            ++mismatches;
            if (mismatches <= 4)
                std::cerr << path << ' ' << a.tag << '=' << user[i] << " freetype_2dot14=" << expected
                          << " glyphometry_2dot14=" << actual << '\n';
        }
        user[i] = a.default_value;
        design[i] = b.def;
    }
    std::cout << path << " axes=" << count << " stored_instances=" << stored
              << " coordinates=" << count * (steps + 1) << " mismatches=" << mismatches << '\n';
    return mismatches == 0;
}
} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        std::cerr << "usage: glyphometry-variable-coordinates FONT [FONT ...]\n";
        return 2;
    }
    const char *input = "FreeType";
    try {
        const Library lib;
        int major, minor, patch;
        FT_Library_Version(lib.lib, &major, &minor, &patch);
        std::cout << "FreeType " << major << '.' << minor << '.' << patch << '\n';
        bool passed = true;
        for (int i = 1; i < argc; ++i) {
            input = argv[i];
            passed &= compare(lib, input);
        }
        return passed ? 0 : 1;
    } catch (const std::exception &e) {
        std::cerr << input << ": " << e.what() << '\n';
        return 2;
    }
}
