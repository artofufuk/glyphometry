#pragma once
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/design.hpp>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace glyphometry::detail {
struct GridLetter {
    std::uint32_t scalar{};
    unsigned advance{};
    std::vector<std::vector<OutlinePoint>> contours;
};

// Letters are ordered by scalar and exclude .notdef. The writer adds it at GID 0.
std::vector<std::uint8_t> write_truetype(const std::string &family, const std::string &postscript,
                                        unsigned upem, int ascent, int descent,
                                        std::span<const GridLetter> letters,
                                        std::span<const KerningPair> pairs = {});
} // namespace glyphometry::detail
