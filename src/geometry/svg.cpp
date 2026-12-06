#include <glyphometry/glyph_math.hpp>

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace glyphometry {
namespace {

struct PlacedGlyph {
    const Outline *outline;
    double xmin, ymin, xmax, ymax;
    double x_offset;
};

} // namespace

std::string to_svg(const std::vector<Outline> &outlines, double padding, double gap) {
    if (padding < 0 || gap < 0)
        throw std::invalid_argument("SVG padding and gap must be non-negative");

    std::vector<PlacedGlyph> placed;
    double cursor_x = 0.0;
    double global_ymin = 0.0, global_ymax = 0.0;
    bool has_any = false;

    for (const auto &o : outlines) {
        const auto b = bounds(o);
        if (!b)
            continue;
        const double xmin = b->xmin.convert_to<double>();
        const double ymin = b->ymin.convert_to<double>();
        const double xmax = b->xmax.convert_to<double>();
        const double ymax = b->ymax.convert_to<double>();
        const double x_offset = cursor_x - xmin;
        placed.push_back({&o, xmin, ymin, xmax, ymax, x_offset});
        cursor_x += (xmax - xmin) + gap;
        if (!has_any) {
            global_ymin = ymin;
            global_ymax = ymax;
            has_any = true;
        } else {
            global_ymin = std::min(global_ymin, ymin);
            global_ymax = std::max(global_ymax, ymax);
        }
    }

    if (!has_any) {
        return "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"200\" height=\"200\" viewBox=\"0 0 200 200\">"
               "<rect width=\"200\" height=\"200\" fill=\"#FFFFFF\"/></svg>\n";
    }

    const double total_w = std::max(1.0, cursor_x - gap);
    const double total_h = std::max(1.0, global_ymax - global_ymin);
    const double scale = 600.0 / total_h;
    const double pad_px = padding * scale;
    const double canvas_w = total_w * scale + 2.0 * pad_px;
    const double canvas_h = total_h * scale + 2.0 * pad_px;

    auto sx = [&](double x, double x_offset) { return pad_px + (x + x_offset) * scale; };
    auto sy = [&](double y) { return pad_px + (global_ymax - y) * scale; };

    std::ostringstream svg;
    svg << std::fixed << std::setprecision(2);
    svg << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << canvas_w << "\" height=\"" << canvas_h
        << "\" viewBox=\"0 0 " << canvas_w << " " << canvas_h << "\">\n";
    svg << "  <rect width=\"" << canvas_w << "\" height=\"" << canvas_h << "\" fill=\"#FFFFFF\"/>\n";

    // Solid black glyph fills.
    for (const auto &g : placed) {
        svg << "  <path d=\"";
        for (const auto &c : g.outline->contours) {
            if (c.empty())
                continue;
            svg << "M " << sx(c.front().front().x.convert_to<double>(), g.x_offset) << " "
                << sy(c.front().front().y.convert_to<double>());
            for (const auto &s : c) {
                if (s.size() == 2) {
                    svg << " L " << sx(s[1].x.convert_to<double>(), g.x_offset) << " "
                        << sy(s[1].y.convert_to<double>());
                } else if (s.size() == 3) {
                    svg << " Q " << sx(s[1].x.convert_to<double>(), g.x_offset) << " "
                        << sy(s[1].y.convert_to<double>()) << " "
                        << sx(s[2].x.convert_to<double>(), g.x_offset) << " "
                        << sy(s[2].y.convert_to<double>());
                } else if (s.size() == 4) {
                    svg << " C " << sx(s[1].x.convert_to<double>(), g.x_offset) << " "
                        << sy(s[1].y.convert_to<double>()) << " "
                        << sx(s[2].x.convert_to<double>(), g.x_offset) << " "
                        << sy(s[2].y.convert_to<double>()) << " "
                        << sx(s[3].x.convert_to<double>(), g.x_offset) << " "
                        << sy(s[3].y.convert_to<double>());
                }
            }
            svg << " Z ";
        }
        svg << "\" fill=\"#000000\" fill-rule=\"nonzero\"/>\n";
    }

    // Green dots: smooth / curvature-continuous nodes.
    // Red dots: corners, cusps, and interior off-node extrema.
    const double r_dot = 7.0;
    const double stroke_w = 2.4;
    for (const auto &g : placed) {
        for (const auto &c : g.outline->contours) {
            if (c.empty())
                continue;
            const auto js = joins(c);
            for (std::size_t i = 0; i < c.size(); ++i) {
                const Point &pt = c[(i + 1) % c.size()].front();
                const double px = sx(pt.x.convert_to<double>(), g.x_offset);
                const double py = sy(pt.y.convert_to<double>());
                const bool green = (js[i] == Join::smooth || js[i] == Join::curvature_continuous);
                svg << "  <circle cx=\"" << px << "\" cy=\"" << py << "\" r=\"" << r_dot << "\" fill=\""
                    << (green ? "#16A34A" : "#DC2626") << "\" stroke=\"#FFFFFF\" stroke-width=\"" << stroke_w
                    << "\"/>\n";
            }
            for (const auto &s : c) {
                const auto ex = extrema(s);
                for (const auto &t : ex.exact) {
                    const Point pt = evaluate(s, t);
                    svg << "  <circle cx=\"" << sx(pt.x.convert_to<double>(), g.x_offset) << "\" cy=\""
                        << sy(pt.y.convert_to<double>()) << "\" r=\"" << r_dot
                        << "\" fill=\"#DC2626\" stroke=\"#FFFFFF\" stroke-width=\"" << stroke_w << "\"/>\n";
                }
                for (const auto &iv : ex.enclosed) {
                    const Point pt = evaluate(s, (iv[0] + iv[1]) / 2);
                    svg << "  <circle cx=\"" << sx(pt.x.convert_to<double>(), g.x_offset) << "\" cy=\""
                        << sy(pt.y.convert_to<double>()) << "\" r=\"" << r_dot
                        << "\" fill=\"#DC2626\" stroke=\"#FFFFFF\" stroke-width=\"" << stroke_w << "\"/>\n";
                }
            }
        }
    }

    svg << "</svg>\n";
    return svg.str();
}

std::string to_svg(const Outline &outline, double padding) {
    return to_svg(std::vector<Outline>{outline}, padding, 0.0);
}

} // namespace glyphometry
