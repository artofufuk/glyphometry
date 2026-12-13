#pragma once

#include <glyphometry/font.hpp>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace glyphometry::experiments {
using Path = std::filesystem::path;

inline void checked(FT_Error error, std::string_view operation) {
    if (error) throw std::runtime_error(std::string(operation) + " returned FreeType error " + std::to_string(error));
}
struct Library {
    FT_Library lib{};
    Library() { checked(FT_Init_FreeType(&lib), "FT_Init_FreeType"); }
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;
    ~Library() { FT_Done_FreeType(lib); }
};
struct Face {
    FT_Face face{};
    Face(const Library& library, const Path& path) {
        checked(FT_New_Face(library.lib, path.string().c_str(), 0, &face), "FT_New_Face");
    }
    // The caller keeps the source alive and unchanged for this face's lifetime.
    Face(const Library& library, std::span<const std::uint8_t> bytes) {
        if (!std::in_range<FT_Long>(bytes.size()))
            throw std::length_error("Input exceeds FreeType's memory face length");
        checked(FT_New_Memory_Face(library.lib, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &face),
                "FT_New_Memory_Face");
    }
    Face(const Face&) = delete;
    Face& operator=(const Face&) = delete;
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
inline constexpr FT_Int32 flags = FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP | FT_LOAD_IGNORE_TRANSFORM;

inline Outline read_outline(const Face& ref, FT_UInt gid) {
    checked(FT_Load_Glyph(ref.face, gid, flags), "FT_Load_Glyph");
    if (ref.face->glyph->format != FT_GLYPH_FORMAT_OUTLINE) throw std::runtime_error("FreeType non-outline slot");
    checked(FT_Outline_Check(&ref.face->glyph->outline), "FT_Outline_Check");
    Paths paths;
    const FT_Outline_Funcs ops{Paths::move, Paths::line, Paths::conic, Paths::cubic, 1, 0};
    checked(FT_Outline_Decompose(&ref.face->glyph->outline, &ops, &paths), "FT_Outline_Decompose");
    std::erase_if(paths.contours, [](const Contour& contour) { return contour.empty(); });
    Outline result;
    result.units_per_em = ref.face->units_per_EM;
    result.contours = std::move(paths.contours);
    return result;
}

} // namespace glyphometry::experiments
