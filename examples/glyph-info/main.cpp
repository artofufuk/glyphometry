// Prints exact geometry of one glyph: contour directions, node joins,
// missing extreme points, bounds, perimeter, area, centroid and principal axis.
//
//   glyphometry-glyph-info font.ttf gid

#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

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
    if (argc >= 5 && std::string(argv[1]) == "--svg") {
        const std::filesystem::path out_path(argv[2]);
        const Font font{std::filesystem::path(argv[3])};
        std::vector<Outline> outlines;
        for (int i = 4; i < argc; ++i)
            outlines.push_back(font.outline(static_cast<GlyphId>(std::stoul(argv[i]))));
        std::ofstream out(out_path);
        if (!out)
            throw std::runtime_error("Cannot open output SVG path");
        out << to_svg(outlines);
        return 0;
    }
    if (argc != 3 && argc != 5) {
        std::cerr << "usage: glyphometry-glyph-info font gid [font2 gid2]\n"
                  << "       glyphometry-glyph-info --svg out.svg font gid [gid2 ...]\n";
        return 2;
    }
    const Font font{std::filesystem::path(argv[1])};
    const auto gid = static_cast<GlyphId>(std::stoul(argv[2]));
    const auto outline = font.outline(gid);
    if (argc == 5) {
        const Font font2{std::filesystem::path(argv[3])};
        const auto gid2 = static_cast<GlyphId>(std::stoul(argv[4]));
        const auto outline2 = font2.outline(gid2);
        std::cout << "comparing glyph " << gid << " (" << outline.contours.size() << " contours, upm "
                  << outline.units_per_em << ") with glyph " << gid2 << " (" << outline2.contours.size()
                  << " contours, upm " << outline2.units_per_em << ")\n";
        if (outline.units_per_em != outline2.units_per_em) {
            std::cout << "different units_per_em; scale one outline before comparing\n";
            return 0;
        }
        const Rational tol(1, 1000);
        if (const auto cd = curve_distance(outline, outline2, tol)) {
            std::cout << "curve distance " << decimal(cd->lower) << " .. " << decimal(cd->upper) << '\n';
        }
        if (const auto fd = fill_distance(outline, outline2, tol)) {
            std::cout << "fill distance " << decimal(fd->lower) << " .. " << decimal(fd->upper)
                      << (fd->overlapping ? " (overlapping)" : "") << '\n';
        }
        if (const auto hd = horizontal_distance(outline, outline2, tol)) {
            std::cout << "horizontal distance " << decimal(hd->lower) << " .. " << decimal(hd->upper) << " at y "
                      << decimal(hd->y) << '\n';
        }
        if (const auto h = hausdorff_distance(outline, outline2, tol)) {
            std::cout << "hausdorff distance " << decimal(h->lower) << " .. " << decimal(h->upper) << " (witness on "
                      << (h->from_b ? "second" : "first") << " outline)\n";
        }
        return 0;
    }
    std::cout << "glyph " << gid;
    if (font.has_stored_names())
        std::cout << " (" << font.names().at(gid) << ")";
    std::cout << ", " << outline.contours.size() << " contours, upm " << outline.units_per_em << '\n';

    for (std::size_t i = 0; i < outline.contours.size(); ++i) {
        const int o = orientation(outline.contours[i]);
        const auto &c = outline.contours[i];
        std::size_t g2 = 0, smooth = 0, cusp = 0, missing = 0, bends = 0, cubic = 0, self_loops = 0;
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
            if (s.size() == 4) {
                ++cubic;
                if (self_intersection(s).kind != SelfIntersection::Kind::none)
                    ++self_loops;
            }
        }
        std::cout << "contour " << i << ": " << c.size() << " segments, "
                  << (o > 0 ? "counterclockwise" : o < 0 ? "clockwise" : "no area") << "\n  nodes: " << g2
                  << " curvature continuous, " << smooth << " smooth, " << cusp << " cusps\n  "
                  << missing << " extremes off nodes, " << bends << " inflections";
        if (self_loops)
            std::cout << ", " << self_loops << " cubic self-intersections";
        std::cout << '\n';
        if (cubic) {
            if (const auto q = to_quadratics(c, Rational(1, 2))) {
                std::cout << "  truetype: " << q->size() << " quadratic segments within 1/2 unit";
                Outline oc, oq;
                oc.units_per_em = oq.units_per_em = outline.units_per_em;
                oc.contours = {c};
                oq.contours = {*q};
                if (const auto h = hausdorff_distance(oc, oq, Rational(1, 1000)))
                    std::cout << " (hausdorff " << decimal(h->lower) << " .. " << decimal(h->upper) << ")";
                std::cout << '\n';
            }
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
