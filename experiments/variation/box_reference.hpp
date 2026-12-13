#pragma once

#include "../reader/freetype_outline.hpp"
#include <glyphometry/grid_bounds.hpp>
#include FT_MULTIPLE_MASTERS_H
#include FT_BBOX_H

namespace glyphometry::experiments {
using Ticks = std::vector<std::int16_t>;

struct Reference {
    FT_Face face;
    std::vector<FT_Fixed> coordinates;

    Reference(FT_Face face, const VariableFont &font) : face(face), coordinates(font.space().axes().size()) {
        if (font.font().glyph_count() != static_cast<std::size_t>(face->num_glyphs) ||
            font.font().units_per_em() != face->units_per_EM)
            throw std::runtime_error("font inventory mismatch");
        checked(FT_Set_Pixel_Sizes(face, 0, face->units_per_EM), "set ppem");
    }

    FT_Outline &load(GlyphId id, const Ticks &ticks) {
        if (ticks.size() != coordinates.size())
            throw std::logic_error("wrong axis count");
        std::transform(ticks.begin(), ticks.end(), coordinates.begin(), [](auto x) { return 4L * x; });
        checked(FT_Set_Var_Blend_Coordinates(face, static_cast<FT_UInt>(coordinates.size()), coordinates.data()),
                "set blend");
        checked(FT_Load_Glyph(face, id, FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING | FT_LOAD_IGNORE_TRANSFORM), "load");
        if (face->glyph->format != FT_GLYPH_FORMAT_OUTLINE)
            throw std::runtime_error("missing outline");
        return face->glyph->outline;
    }
};

inline void match(const FixedGlyph &glyph, std::span<const FixedPoint> points, const FT_Outline &shape) {
    if (points.size() != static_cast<std::size_t>(shape.n_points) ||
        glyph.ends().size() != static_cast<std::size_t>(shape.n_contours))
        throw std::runtime_error("point or contour inventory differs");
    for (std::size_t i = 0; i < glyph.ends().size(); ++i)
        if (glyph.ends()[i] != static_cast<unsigned>(shape.contours[i]))
            throw std::runtime_error("contour endpoint differs");
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto p = shape.points[i];
        // Doubling, then adding two controls for an implied midpoint,
        // must fit even when the FreeType build uses 32-bit positions.
        constexpr FT_Pos bound = 1L << 28;
        if (p.x < -bound || p.x > bound || p.y < -bound || p.y > bound)
            throw std::runtime_error("point outside replay range");
        if (points[i] != FixedPoint{p.x, p.y} || (glyph.flags()[i] & 1) != FT_CURVE_TAG(shape.tags[i]))
            throw std::runtime_error("stored point or tag differs at point " + std::to_string(i));
    }
}

inline GridBox freetype_box(FT_Outline &shape, bool controls) {
    FT_BBox box{};
    if (controls)
        FT_Outline_Get_CBox(&shape, &box);
    else
        checked(FT_Outline_Get_BBox(&shape, &box), "bbox");
    return {box.xMin, box.yMin, box.xMax, box.yMax};
}
} // namespace glyphometry::experiments
