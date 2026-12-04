// Prints exact geometry of one glyph: contour directions, bounds, area,
// centroid and principal axis.
//
//   glyphometry-glyph-info font.ttf gid

#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <sstream>
#include <string>

using namespace glyphometry;

namespace {
std::string decimal(const Rational &v) {
    std::ostringstream s;
    s.precision(6);
    s << std::fixed << v.convert_to<double>();
    return s.str();
}

const char *stop_name(FillStop stop) {
    switch (stop) {
    case FillStop::complete: return "complete";
    case FillStop::invalid_outline: return "invalid outline";
    case FillStop::not_simple: return "a contour crosses itself";
    case FillStop::contours_meet: return "contours cross or touch";
    case FillStop::depth_limit: return "subdivision depth reached";
    case FillStop::winding_undecided: return "winding undecided";
    }
    return "unknown";
}
} // namespace

int main(int argc, char **argv) try {
    if (argc != 3) {
        std::cerr << "usage: glyphometry-glyph-info font gid\n";
        return 2;
    }
    const Font font{std::filesystem::path(argv[1])};
    const auto gid = static_cast<GlyphId>(std::stoul(argv[2]));
    const auto outline = font.outline(gid);
    std::cout << "glyph " << gid;
    if (font.has_stored_names())
        std::cout << " (" << font.names().at(gid) << ")";
    std::cout << ", " << outline.contours.size() << " contours, upm " << outline.units_per_em << '\n';

    for (std::size_t i = 0; i < outline.contours.size(); ++i) {
        const int o = orientation(outline.contours[i]);
        std::cout << "contour " << i << ": " << outline.contours[i].size() << " segments, "
                  << (o > 0 ? "counterclockwise" : o < 0 ? "clockwise" : "no area") << '\n';
    }

    if (const auto b = bounds(outline)) {
        std::cout << "bounds" << (b->exact ? " (exact)" : " (enclosing)") << ": x " << b->xmin << " .. " << b->xmax
                  << ", y " << b->ymin << " .. " << b->ymax << '\n';
    }

    const auto fill = fill_moments(outline);
    std::cout << "fill certificate: " << stop_name(fill.stop) << '\n';
    if (fill.stop == FillStop::complete) {
        const bool truetype = with_direction(outline, Direction::truetype)->contours == outline.contours;
        const bool postscript = with_direction(outline, Direction::postscript)->contours == outline.contours;
        std::cout << "directions: "
                  << (truetype ? "truetype" : postscript ? "postscript" : "mixed, correction available") << '\n';
    }
    if (const auto m = mass_properties(outline)) {
        std::cout << "area " << m->area << " (" << decimal(m->area) << ")\n"
                  << "centroid " << decimal(m->centroid.x) << ", " << decimal(m->centroid.y) << '\n'
                  << "principal axis " << principal_angle(*m) * 180 / std::numbers::pi << " degrees\n";
    }
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
