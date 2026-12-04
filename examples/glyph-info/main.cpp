// Prints exact geometry of one glyph: contour directions, node joins,
// missing extreme points, bounds, perimeter, area, centroid and principal axis.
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
        const auto &c = outline.contours[i];
        std::size_t g2 = 0, smooth = 0, cusp = 0, missing = 0, bends = 0, cubic = 0;
        for (const auto j : joins(c)) {
            g2 += j == Join::curvature_continuous;
            smooth += j == Join::smooth;
            cusp += j == Join::cusp;
        }
        for (const auto &s : c) {
            const auto e = extrema(s);
            const auto f = inflections(s);
            missing += e.exact.size() + e.enclosed.size();
            bends += f.exact.size() + f.enclosed.size();
            cubic += s.size() == 4;
        }
        std::cout << "contour " << i << ": " << c.size() << " segments, "
                  << (o > 0 ? "counterclockwise" : o < 0 ? "clockwise" : "no area") << "\n  nodes: " << g2
                  << " curvature continuous, " << smooth << " smooth, " << cusp << " cusps\n  "
                  << missing << " extremes off nodes, " << bends << " inflections\n";
        if (cubic) {
            if (const auto q = to_quadratics(c, Rational(1, 2)))
                std::cout << "  truetype: " << q->size() << " quadratic segments within 1/2 unit\n";
        }
    }

    if (const auto b = bounds(outline)) {
        std::cout << "bounds" << (b->exact ? " (exact)" : " (enclosing)") << ": x " << b->xmin << " .. " << b->xmax
                  << ", y " << b->ymin << " .. " << b->ymax << '\n';
    }

    if (const auto b = bounds(outline)) {
        // Where the outline starts and ends at half its height, as a spacing tool measures.
        const Rational h = (b->ymin + b->ymax) / 2;
        const auto x = crossings(outline, h);
        if (!x.empty())
            std::cout << "at y " << decimal(h) << ": x " << decimal(x.front().x_lower) << " .. "
                      << decimal(x.back().x_upper) << ", " << x.size() << " crossings\n";
    }
    const auto perimeter = arc_length(outline, Rational(1, 1000));
    std::cout << "perimeter " << decimal(perimeter.lower) << " .. " << decimal(perimeter.upper) << '\n';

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
