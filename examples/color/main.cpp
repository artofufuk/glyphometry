// Shows what a font says about the color of a glyph, or writes the glyph to a
// file: its layers and paints as SVG, its picture, or its SVG document.
//
//   glyphometry-color font.ttf 🎨 [--palette 1] [--location wght=650,...] [--save glyph.svg]
//
// The glyph is a character, or its number after a colon, as in :42.

#include <glyphometry/color.hpp>
#include <glyphometry/font.hpp>
#include <glyphometry/shaper.hpp>
#include <glyphometry/variable.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace glyphometry;

namespace {

// Outlines at the location of the font, of glyphs with color too.
class Outlines {
  public:
    Outlines(const FontFace &face, const AxisLocation &location) : font_(face) {
        if (font_.is_variable()) {
            variable_.emplace(font_);
            normalized_ = variable_->space().normalize_tags(location);
        }
    }
    std::string path(GlyphId glyph) const {
        const auto outline = variable_ ? variable_->outline_at(glyph, normalized_) : font_.stored_outline(glyph);
        std::ostringstream out;
        const auto point = [&](const Point &p) {
            out << p.x.convert_to<double>() << ' ' << p.y.convert_to<double>() << ' ';
        };
        for (const auto &contour : outline.contours) {
            if (contour.empty())
                continue;
            out << 'M';
            point(contour.front().front());
            for (const auto &segment : contour) {
                out << (segment.size() == 2 ? 'L' : segment.size() == 3 ? 'Q' : 'C');
                std::for_each(segment.begin() + 1, segment.end(), point);
            }
            out << 'Z';
        }
        return out.str();
    }

  private:
    Font font_;
    std::optional<VariableFont> variable_;
    std::vector<Rational> normalized_;
};

// SVG has no sweep gradients and only some of the composite modes. A paint
// that needs others is reported and not drawn as something else.
class SvgWriter {
  public:
    SvgWriter(const ColorFont &colors, std::size_t palette, const Outlines &outlines)
        : colors_(colors), palette_(palette), outlines_(outlines) {}

    std::string write(const Paint &paint, const GlyphBox &box) {
        const auto width = box.x_max - box.x_min, height = box.y_max - box.y_min;
        std::ostringstream out;
        body_ << "<g transform=\"scale(1 -1)\">\n";
        draw(paint);
        body_ << "</g>\n";
        out << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"" << box.x_min << ' ' << -box.y_max << ' ' << width
            << ' ' << height << "\">\n<defs>\n"
            << definitions_.str() << "</defs>\n" << body_.str() << "</svg>\n";
        return out.str();
    }

  private:
    template <class Step> static const Step *step(const Paint &paint) { return std::get_if<Step>(&paint.step); }

    std::string name() { return "p" + std::to_string(++count_); }

    // The attribute that fills with a color or gradient, or nothing for other paints.
    std::optional<std::string> fill(const Paint &paint) {
        if (const auto *solid = step<Paint::Solid>(paint))
            return "fill" + color("", solid->color);
        if (step<Paint::SweepGradient>(paint))
            throw Unsupported("SVG has no sweep gradients");
        const auto *linear = step<Paint::LinearGradient>(paint);
        const auto *radial = step<Paint::RadialGradient>(paint);
        if (!linear && !radial)
            return std::nullopt;
        const auto id = name();
        const auto &line = linear ? linear->line : radial->line;
        if (line.stops.empty())
            return "fill=\"none\"";
        // SVG only takes offsets from 0 to 1, so the ends move to the stops.
        const double first = line.stops.front().offset, last = line.stops.back().offset;
        const auto between = [](double a, double b, double t) { return a + (b - a) * t; };
        if (linear) {
            const auto &p = linear->points;
            // Colors run at a right angle to the line from the first point to the third.
            const double rx = p[5] - p[1], ry = p[0] - p[4], length = rx * rx + ry * ry;
            const double along = length ? ((p[2] - p[0]) * rx + (p[3] - p[1]) * ry) / length : 0;
            const double x = p[0] + along * rx, y = p[1] + along * ry;
            definitions_ << "<linearGradient id=\"" << id << "\" x1=\"" << between(p[0], x, first) << "\" y1=\""
                         << between(p[1], y, first) << "\" x2=\"" << between(p[0], x, last) << "\" y2=\""
                         << between(p[1], y, last) << '"';
        } else {
            const auto &c = radial->circles;
            const auto at = [&](std::size_t i, double t) { return between(c[i], c[i + 3], t); };
            definitions_ << "<radialGradient id=\"" << id << "\" fx=\"" << at(0, first) << "\" fy=\"" << at(1, first)
                         << "\" fr=\"" << std::max(0.0, at(2, first)) << "\" cx=\"" << at(0, last) << "\" cy=\""
                         << at(1, last) << "\" r=\"" << std::max(0.0, at(2, last)) << '"';
        }
        constexpr const char *spread[] = {"pad", "repeat", "reflect"};
        definitions_ << " gradientUnits=\"userSpaceOnUse\" spreadMethod=\"" << spread[static_cast<int>(line.extend)]
                     << "\">\n";
        for (const auto &stop : line.stops) {
            const double offset = last > first ? (stop.offset - first) / (last - first) : 0;
            definitions_ << "<stop offset=\"" << offset << "\" stop-" << color("color", stop.color) << "/>\n";
        }
        definitions_ << (linear ? "</linearGradient>\n" : "</radialGradient>\n");
        return "fill=\"url(#" + id + ")\"";
    }

    // name="#rrggbb" and, unless it is one, the opacity.
    std::string color(const std::string &name, const PaletteColor &color) const {
        const auto c = colors_.resolve(color, palette_);
        char text[8];
        std::snprintf(text, sizeof text, "#%02x%02x%02x", unsigned{c.red}, unsigned{c.green}, unsigned{c.blue});
        const std::string value = name + "=\"" + text + '"';
        if (c.alpha == 255)
            return value;
        return value + (name.empty() ? " fill-opacity=\"" : " stop-opacity=\"") + std::to_string(c.alpha / 255.0) + '"';
    }

    void draw(const Paint &paint) {
        if (const auto attribute = fill(paint)) {
            // A fill without an outline covers everything.
            body_ << "<rect x=\"-65536\" y=\"-65536\" width=\"131072\" height=\"131072\" " << *attribute << "/>\n";
        } else if (const auto *outline = step<Paint::Outline>(paint)) {
            const auto path = outlines_.path(outline->glyph);
            const auto &below = paint.below.at(0);
            if (const auto inside = fill(below)) {
                body_ << "<path " << *inside << " d=\"" << path << "\"/>\n";
                return;
            }
            clip("<path d=\"" + path + "\"/>", paint);
        } else if (const auto *glyph = step<Paint::Glyph>(paint)) {
            if (!glyph->clip) {
                for (const auto &below : paint.below)
                    draw(below);
                return;
            }
            const auto &b = *glyph->clip;
            std::ostringstream box;
            box << "<rect x=\"" << b[0] << "\" y=\"" << b[1] << "\" width=\"" << b[2] - b[0] << "\" height=\""
                << b[3] - b[1] << "\"/>";
            clip(box.str(), paint);
        } else if (const auto *transform = step<Paint::Transform>(paint)) {
            body_ << "<g transform=\"matrix(";
            for (const auto value : transform->matrix)
                body_ << value << ' ';
            group(")\"", paint);
        } else if (const auto *composite = step<Paint::Composite>(paint)) {
            blend(composite->mode, paint);
        } else {
            for (const auto &below : paint.below)
                draw(below);
        }
    }

    void clip(const std::string &shape, const Paint &paint) {
        const auto id = name();
        definitions_ << "<clipPath id=\"" << id << "\">" << shape << "</clipPath>\n";
        body_ << "<g clip-path=\"url(#" << id;
        group(")\"", paint);
    }

    void group(const char *end, const Paint &paint) {
        body_ << end << ">\n";
        for (const auto &below : paint.below)
            draw(below);
        body_ << "</g>\n";
    }

    void blend(Paint::Mode mode, const Paint &paint) {
        using Mode = Paint::Mode;
        const auto &source = paint.below.at(0), &backdrop = paint.below.at(1);
        if (mode == Mode::source_in || mode == Mode::backdrop_in) {
            const auto id = name();
            const bool shows_source = mode == Mode::source_in;
            std::ostringstream outer;
            std::swap(outer, body_);
            draw(shows_source ? backdrop : source);
            std::swap(outer, body_);
            definitions_ << "<mask id=\"" << id << "\" mask-type=\"alpha\" maskUnits=\"userSpaceOnUse\" x=\"-65536\" "
                         << "y=\"-65536\" width=\"131072\" height=\"131072\">\n" << outer.str() << "</mask>\n";
            body_ << "<g mask=\"url(#" << id << ")\">\n";
            draw(shows_source ? source : backdrop);
            body_ << "</g>\n";
            return;
        }
        static constexpr const char *names[] = {"screen", "overlay", "darken", "lighten", "color-dodge", "color-burn",
                                                "hard-light", "soft-light", "difference", "exclusion", "multiply",
                                                "hue", "saturation", "color", "luminosity"};
        if (mode < Mode::screen && mode != Mode::source_over)
            throw Unsupported("SVG cannot compose two paints in the way of this font");
        body_ << "<g style=\"isolation:isolate\">\n";
        draw(backdrop);
        body_ << "<g style=\"mix-blend-mode:"
              << (mode == Mode::source_over ? "normal"
                                            : names[static_cast<int>(mode) - static_cast<int>(Mode::screen)])
              << "\">\n";
        draw(source);
        body_ << "</g>\n</g>\n";
    }

    const ColorFont &colors_;
    std::size_t palette_;
    const Outlines &outlines_;
    std::ostringstream definitions_, body_;
    int count_ = 0;
};

GlyphId find_glyph(const FontFace &face, const std::string &text) {
    if (text.size() > 1 && text[0] == ':')
        return static_cast<GlyphId>(std::stoul(text.substr(1)));
    std::u32string characters;
    for (const unsigned char byte : text) {
        if ((byte & 0xC0) != 0x80)
            characters += byte < 0x80 ? byte : byte < 0xE0 ? byte & 0x1F : byte < 0xF0 ? byte & 0x0F : byte & 0x07;
        else if (!characters.empty())
            characters.back() = characters.back() << 6 | (byte & 0x3F);
    }
    // Shaping joins the characters of an emoji.
    const auto glyphs = Shaper(face).shape(characters);
    if (glyphs.size() != 1)
        throw std::invalid_argument("the text is not one glyph in this font");
    return glyphs[0].glyph;
}

AxisLocation read_location(const std::string &text) {
    AxisLocation location;
    std::istringstream in(text);
    for (std::string item; std::getline(in, item, ',');) {
        const auto equals = item.find('=');
        if (equals != 4)
            throw std::invalid_argument("write a location as wght=650,wdth=80");
        location[item.substr(0, equals)] = Rational(std::stod(item.substr(equals + 1)));
    }
    return location;
}

} // namespace

int main(int argc, char **argv) try {
    if (argc < 3) {
        std::cerr << "usage: glyphometry-color font glyph [--palette N] [--location wght=650,...] [--save file]\n";
        return 2;
    }
    std::size_t palette = 0;
    AxisLocation location;
    std::string save;
    for (int i = 3; i + 1 < argc; i += 2) {
        const std::string option = argv[i];
        if (option == "--palette")
            palette = std::stoul(argv[i + 1]);
        else if (option == "--location")
            location = read_location(argv[i + 1]);
        else if (option == "--save")
            save = argv[i + 1];
        else
            throw std::invalid_argument("unknown option " + option);
    }

    const FontFace face{std::filesystem::path(argv[1])};
    const auto glyph = find_glyph(face, argv[2]);
    const ColorFont colors(face, location);
    const auto paint = colors.paint(glyph);
    const auto picture = colors.picture(glyph);
    const auto document = colors.svg(glyph);

    std::cout << "glyph " << glyph << ": " << (paint ? "layers " : "") << (picture ? "picture " : "")
              << (document ? "svg " : "") << (colors.describes(glyph) ? "\n" : "no color\n");
    for (std::size_t i = 0; i < colors.palettes().size(); ++i) {
        std::cout << "palette " << i << ':';
        for (const auto &c : colors.palettes()[i].colors) {
            char text[10];
            std::snprintf(text, sizeof text, "%02x%02x%02x%02x", unsigned{c.red}, unsigned{c.green}, unsigned{c.blue},
                          unsigned{c.alpha});
            std::cout << ' ' << text;
        }
        std::cout << '\n';
    }
    if (picture)
        std::cout << "picture: " << picture->format << ' ' << picture->width << 'x' << picture->height << " for "
                  << picture->pixels_per_em << " pixels per em\n";
    if (save.empty())
        return 0;

    std::ofstream out(save, std::ios::binary);
    if (paint) {
        const auto up = static_cast<int>(face.units_per_em());
        GlyphBox box{0, -up / 4, static_cast<int>(GlyphMetrics(face, location).advance(glyph)), up};
        if (const auto &clip = std::get<Paint::Glyph>(paint->step).clip)
            box = {static_cast<int>(std::floor((*clip)[0])), static_cast<int>(std::floor((*clip)[1])),
                   static_cast<int>(std::ceil((*clip)[2])), static_cast<int>(std::ceil((*clip)[3]))};
        const Outlines outlines(face, location);
        out << SvgWriter(colors, palette, outlines).write(*paint, box);
    } else if (document) {
        out << *document;
    } else if (picture) {
        out.write(reinterpret_cast<const char *>(picture->data.data()),
                  static_cast<std::streamsize>(picture->data.size()));
    } else {
        throw std::invalid_argument("the glyph has no color");
    }
    if (!out.flush())
        throw std::runtime_error("cannot write " + save);
    std::cout << "wrote " << save << '\n';
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
