#include <glyphometry/font.hpp>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

#include <array>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace glyphometry;
using Path = std::filesystem::path;

void checked(FT_Error error, std::string_view operation) {
    if (error) throw std::runtime_error(std::string(operation) + " returned FreeType error " + std::to_string(error));
}
struct Library {
    FT_Library lib{};
    Library() { checked(FT_Init_FreeType(&lib), "FT_Init_FreeType"); }
    ~Library() { FT_Done_FreeType(lib); }
};
struct Face {
    FT_Face face{};
    Face(const Library& library, const Path& path) {
        checked(FT_New_Face(library.lib, path.string().c_str(), 0, &face), "FT_New_Face");
    }
    ~Face() { FT_Done_Face(face); }
};
struct Paths {
    std::vector<Contour> contours;
    Point here{};
    static Point convert(const FT_Vector* p) {
        return {Rational(p->x)/2, Rational(p->y)/2};
    }
    static int move(const FT_Vector* to, void* output) {
        auto& p = *static_cast<Paths*>(output);
        p.here = convert(to);
        p.contours.emplace_back();
        return 0;
    }
    static int line(const FT_Vector* to, void* output) {
        auto& p = *static_cast<Paths*>(output);
        auto next = convert(to);
        if (next != p.here) p.contours.back().push_back({p.here, next});
        p.here = next;
        return 0;
    }
    static int conic(const FT_Vector* control, const FT_Vector* to, void* output) {
        auto& p = *static_cast<Paths*>(output);
        auto next = convert(to);
        p.contours.back().push_back({p.here, convert(control), next});
        p.here = next;
        return 0;
    }
    static int cubic(const FT_Vector* a, const FT_Vector* b, const FT_Vector* to, void* output) {
        auto& p = *static_cast<Paths*>(output);
        auto next = convert(to);
        p.contours.back().push_back({p.here, convert(a), convert(b), next});
        p.here = next;
        return 0;
    }
};
constexpr FT_Int32 flags = FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP | FT_LOAD_IGNORE_TRANSFORM;

bool probe(const Face& ref, const Font& native, GlyphId gid, std::string_view name, bool quiet = false) {
    checked(FT_Load_Glyph(ref.face, gid, flags), "FT_Load_Glyph");
    if (ref.face->glyph->format != FT_GLYPH_FORMAT_OUTLINE) throw std::runtime_error("FreeType non-outline slot");
    checked(FT_Outline_Check(&ref.face->glyph->outline), "FT_Outline_Check");
    Paths paths;
    const FT_Outline_Funcs ops{Paths::move, Paths::line, Paths::conic, Paths::cubic, 1, 0};
    checked(FT_Outline_Decompose(&ref.face->glyph->outline, &ops, &paths), "FT_Outline_Decompose");
    std::erase_if(paths.contours, [](const Contour& contour) { return contour.empty(); });
    const auto result = native.outline(gid);
    bool same = result.units_per_em == ref.face->units_per_EM && result.contours == paths.contours;
    if (quiet && same) return true;
    std::cout << "gid=" << gid << " case=" << name;
    std::size_t segments = 0, controls = 0;
    for (const auto& contour : paths.contours) for (const auto& segment : contour) {
        ++segments;
        controls += segment.size();
    }
    std::cout << " contours=" << paths.contours.size() << " segments=" << segments
              << " control_entries=" << controls << " matched=" << std::boolalpha << same;
    if (!paths.contours.empty() && !result.contours.empty()) {
        auto a = paths.contours.front().front().front(), b = result.contours.front().front().front();
        std::cout << " first_reference=(" << a.x << ',' << a.y << ") first_native=(" << b.x << ',' << b.y << ')';
    }
    std::cout << '\n';
    return same;
}
unsigned inventory(const Library& lib, const Path& dir) {
    const std::pair<const char*, const char*> pins[] = {
        {"historical/DejaVuSans-2.35.ttf", "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22"},
        {"historical/DejaVuSans-2.36.ttf", "511f7641ba7f59b2fc6bef4a53e4cc7ee1b0fbe8aae4a097a875d32af07b7d2d"},
        {"bangers/Bangers-2.000.ttf", "6c5874194064636ba5247288704aa31f3b48345df405598a0f4cee4b066a7009"},
        {"bangers/Bangers-2.100.ttf", "1f9bcc5a779979918a0b8bbff38c87378040f0e52a45eecd47be7b2c6da363c2"},
        {"fira/baseline.ttf", "c6301209678cd07a18d275736864590125470ded22f1341183286963bb054b2b"},
        {"fira/candidate.ttf", "b6ff9bcc74564e46d0317095b7049a5be1776983d36a1cbf863d0747ecf50216"}
    };
    unsigned failures = 0;
    for (const auto& [file, pin] : pins) {
        Font native(dir/file);
        Face ref(lib, dir/file);
        if (native.sha256() != pin || native.glyph_count() != static_cast<std::size_t>(ref.face->num_glyphs))
            throw std::runtime_error("Unpinned font or incorrect glyph count");
        unsigned different = 0, unsupported = 0;
        for (unsigned gid = 0; gid < native.glyph_count(); ++gid) {
            try { different += !probe(ref, native, static_cast<GlyphId>(gid), "inventory", true); }
            catch (const Unsupported&) { ++unsupported; }
        }
        std::cout << "font=" << file << " sha256=" << pin << " gids=" << native.glyph_count()
                  << " mismatches=" << different << " unsupported=" << unsupported << '\n';
        failures += different + unsupported;
    }
    return failures;
}
struct Probe { GlyphId gid; std::string_view name; };
unsigned test(const Library& lib, const Path& path, std::string_view digest, std::initializer_list<Probe> probes) {
    Font native(path);
    if (native.sha256() != digest) throw std::runtime_error("Unpinned input " + path.string());
    Face ref(lib,path);
    if (native.glyph_count() != static_cast<std::size_t>(ref.face->num_glyphs))
        throw std::runtime_error("Glyph inventory mismatch");
    std::cout << "font=" << path.filename().string() << " sha256=" << digest << " upem=" << ref.face->units_per_EM << '\n';
    unsigned differences = 0;
    for (const auto& [gid,name] : probes) differences += !probe(ref,native,gid,name);
    return differences;
}
}
int main(int argc, char** argv) {
    try {
        if (argc != 3) throw std::runtime_error("Usage: reader_differential READER_FIXTURE_DIR HISTORICAL_FIXTURE_DIR | --inventory FIXTURES");
        Library lib;
        int major, minor, patch;
        FT_Library_Version(lib.lib, &major, &minor, &patch);
        std::cout << "FreeType=" << major << '.' << minor << '.' << patch
                  << " flags=NO_SCALE|NO_HINTING|NO_BITMAP|IGNORE_TRANSFORM decompose_shift=1 delta=0\n";
        if (std::string_view(argv[1]) == "--inventory") return inventory(lib, argv[2]) != 0;
        const Path fixtures(argv[1]), historical(argv[2]);
        unsigned differences = test(lib, fixtures/"coordinate-cases.ttf",
            "a26a848065b0d8c911f042ed516a615509c9bfbfbd0370e5c1be694575b2942a",
            {{0,"empty"},{1,"simple-bearing"},{2,"composite-bearing"},{3,"nested-reflected"},
             {4,"flat-composite-equivalent"},{5,"inherit-child-metrics"},{6,"implied-half-unit"},
             {7,"two-by-two"},{8,"positive-scaled-offset"},{10,"inherit-untranslated"},{11,"nested-inherited-metrics"},
             {13,"positive-scale-inherited-metrics"},{14,"inherit-with-second-sibling"}});
        differences += test(lib, fixtures/"cubic-cases.otf",
            "e0f5828ac5ee3c99cacd949d7b1424a1c227c634b15f03f791db831d2104953c",
            {{0,"empty-cff"},{1,"type2-line-and-cubic"}});
        differences += test(lib, historical/"DejaVuSans-2.36.ttf",
            "511f7641ba7f59b2fc6bef4a53e4cc7ee1b0fbe8aae4a097a875d32af07b7d2d",
            {{36,"A"},{50,"O"},{152,"Odieresis"},{184,"odieresis"},{2960,"uni20BA"}});
        std::cout << "mismatches=" << differences << '\n';
        return differences != 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
