#include "profile.hpp"
#include "glyf.hpp"

#include <algorithm>
#include <stdexcept>

namespace glyphometry::tyq {
namespace {
void require(bool ok, const char *message) {
    if (!ok)
        throw std::invalid_argument(message);
}

void check_box(sfnt::Bytes glyph, const sfnt::GridOutline &shape, int bearing) {
    const auto [xmin, xmax] = std::ranges::minmax_element(shape.points, {}, &FixedPoint::x);
    const auto [ymin, ymax] = std::ranges::minmax_element(shape.points, {}, &FixedPoint::y);
    require(xmin->x == bearing && xmin->x == glyph.i16(2) && ymin->y == glyph.i16(4) &&
            xmax->x == glyph.i16(6) && ymax->y == glyph.i16(8), "Inconsistent glyph bounds or bearing");
}
} // namespace

void validate_profile(const FontFace &face, std::stop_token stop) {
    // PairTemplate has already verified the directory, including every required tag.
    const auto table = [&](std::string_view tag) { return sfnt::Bytes{face.table(tag).value()}; };
    const auto head = table("head"), maxp = table("maxp"), loca = table("loca"), glyf = table("glyf");
    const auto hhea = table("hhea"), hmtx = table("hmtx");
    require(head.i16(50) == 1 && head.i16(52) == 0, "Expected long offsets and standard glyph data");
    require(maxp.size() == 32 && maxp.u32(0) == 0x10000 && maxp.u32(10) == 0 && maxp.u16(14) == 1 &&
            std::ranges::all_of(maxp.tail(16).data, [](auto b) { return b == 0; }),
            "Expected an unhinted simple TrueType profile");
    const std::size_t count = maxp.u16(4);
    require(count >= 2 && count <= 4097, "Invalid glyph count");
    require(hhea.size() == 36 && hhea.u16(34) == count && hmtx.size() == 4 * count,
            "Expected complete horizontal metrics");
    require(loca.size() == 4 * (count + 1) && !loca.u32(0) && loca.u32(4 * count) == glyf.size(),
            "Invalid glyph offset table");

    sfnt::GridOutline shape;
    std::size_t total = 0, max_points = 0, max_contours = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (stop.stop_requested())
            throw std::runtime_error("TYQ operation cancelled");
        const std::size_t first = loca.u32(4 * i), last = loca.u32(4 * (i + 1));
        require(first <= last && !(last % 4) && last <= glyf.size(), "Inconsistent glyph offsets");
        const auto bearing = hmtx.i16(4 * i + 2);
        if (first == last) {
            require(i && !bearing, "Missing .notdef or inconsistent empty glyph");
            continue;
        }
        const auto glyph = glyf.slice(first, last - first);
        const int contours = glyph.i16(0);
        require(contours > 0 && !glyph.u16(10 + 2 * contours), "Expected simple glyph without instructions");
        const std::size_t points = glyph.u16(8 + 2 * contours) + 1u;
        require(points <= 32767, "Glyph exceeds the writer point limit");
        // The writer adds .notdef separately from the design's point budget.
        if (i) {
            total += points;
            require(total <= 262144, "Font exceeds the writer point budget");
        }
        std::size_t decoded = 0;
        sfnt::read_grid_into(glyph, static_cast<unsigned>(contours), decoded, shape);
        check_box(glyph, shape, bearing);
        max_points = std::max(max_points, points);
        max_contours = std::max(max_contours, shape.ends.size());
    }
    require(max_points == maxp.u16(6) && max_contours == maxp.u16(8), "Inconsistent maxp limits");
}
} // namespace glyphometry::tyq
