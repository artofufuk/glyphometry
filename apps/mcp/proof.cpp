#include "proof.hpp"

#include "png.hpp"
#include "raster.hpp"
#include "unicode.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace glyphometry::mcp {
namespace {

constexpr std::size_t kMaxScalars = 96;
constexpr unsigned kMinPpem = 12, kMaxPpem = 192;
constexpr std::size_t kMaxLetters = 65536, kMaxKerningPairs = 262144;
constexpr std::size_t kMaxUniqueSegments = 16384, kMaxTotalSegments = 32768;
constexpr std::size_t kMaxTotalEdges = 500000;
constexpr std::size_t kMaxCoordBits = 4096;
constexpr std::size_t kMaxSvgBytes = 2 * 1024 * 1024;
constexpr int kMaxDim = 2048;
constexpr std::int64_t kMaxPixels = 500000;

void check_stop(const std::stop_token &stop) {
    if (stop.stop_requested())
        throw std::runtime_error("proof cancelled");
}

double checked_coord(const Rational &r) {
    using boost::multiprecision::cpp_int;
    if (r < -32768 || r > 32768)
        throw std::invalid_argument("coordinate out of range");
    if (r == 0)
        return 0.0;
    cpp_int n = abs(numerator(r)), d = denominator(r);
    const std::size_t bits = std::max(msb(n), msb(d));
    if (bits > kMaxCoordBits)
        throw std::invalid_argument("coordinate bit limit exceeded");
    // Keep both parts within the range of a double.
    if (bits > 900) {
        n >>= static_cast<unsigned>(bits - 900);
        d >>= static_cast<unsigned>(bits - 900);
    }
    const double value = n.convert_to<double>() / d.convert_to<double>();
    if (!std::isfinite(value))
        throw std::invalid_argument("non-finite coordinate");
    return r < 0 ? -value : value;
}

struct Bounds {
    double min_x, max_x, min_y, max_y;

    void add(double x, double y) {
        min_x = std::min(min_x, x);
        max_x = std::max(max_x, x);
        min_y = std::min(min_y, y);
        max_y = std::max(max_y, y);
    }
};

// Calls add with the extreme values of one coordinate of a curve that lie
// inside the curve.
template<class Add>
void inner_extrema(const Curve &s, double Vec2::*axis, Add add) {
    const double p0 = s.p[0].*axis, p1 = s.p[1].*axis, p2 = s.p[2].*axis, p3 = s.p[3].*axis;
    constexpr double tiny = 1e-12;
    const auto inside = [](double t) { return t > 0.0 && t < 1.0; };
    if (s.n == 3) {
        const double a = p0 - 2.0 * p1 + p2;
        if (std::abs(a) <= tiny)
            return;
        if (const double t = (p0 - p1) / a; inside(t)) {
            const double u = 1.0 - t;
            add(u * u * p0 + 2.0 * u * t * p1 + t * t * p2);
        }
        return;
    }
    if (s.n != 4)
        return;
    const auto add_at = [&](double t) {
        const double u = 1.0 - t;
        if (inside(t))
            add(u * u * u * p0 + 3.0 * u * u * t * p1 + 3.0 * u * t * t * p2 + t * t * t * p3);
    };
    const double a = -p0 + 3.0 * p1 - 3.0 * p2 + p3, b = p0 - 2.0 * p1 + p2, c = p1 - p0;
    if (std::abs(a) <= tiny) {
        if (std::abs(b) > tiny)
            add_at(-c / (2.0 * b));
    } else if (const double disc = b * b - a * c; disc >= 0.0) {
        add_at((-b - std::sqrt(disc)) / a);
        add_at((-b + std::sqrt(disc)) / a);
    }
}

// The outline of one letter in floating point.
struct Drawing {
    std::vector<Path> paths;
    std::size_t segments{};
    Bounds bounds{}; // of the ink, when there are segments

    void add(Path &path, const Segment &segment) {
        Curve s;
        s.n = static_cast<std::uint8_t>(segment.size());
        for (std::size_t i = 0; i < segment.size(); ++i)
            s.p[i] = {checked_coord(segment[i].x), checked_coord(segment[i].y)};
        const Vec2 start = s.p[0], end = s.p[s.n - 1];
        if (segments == 0)
            bounds = {start.x, start.x, start.y, start.y};
        bounds.add(start.x, start.y);
        bounds.add(end.x, end.y);
        inner_extrema(s, &Vec2::x, [&](double x) { bounds.add(x, start.y); });
        inner_extrema(s, &Vec2::y, [&](double y) { bounds.add(start.x, y); });
        path.push_back(s);
        ++segments;
    }
};

// A line of text set in a design.
class TextLine {
  public:
    TextLine(const FontDesign &design, std::span<const std::uint32_t> scalars, const std::stop_token &stop)
        : options_(design.options), stop_(stop) {
        index(design);
        std::size_t total_segments = 0;
        for (std::size_t i = 0; i < scalars.size(); ++i) {
            check_stop(stop_);
            const auto scalar = scalars[i];
            if (!detail::is_scalar(scalar))
                throw std::invalid_argument("invalid scalar");
            const auto found = letters_.find(scalar);
            if (found == letters_.end())
                throw std::invalid_argument("missing scalar in design");
            const auto [drawing, inserted] = drawing_of_.emplace(scalar, drawings.size());
            if (inserted)
                drawings.push_back(draw(found->second->outline));
            total_segments += drawings[drawing->second].segments;
            if (total_segments > kMaxTotalSegments)
                throw std::runtime_error("total segment limit exceeded");
            const int kerning = i + 1 < scalars.size() ? kerning_between(scalar, scalars[i + 1]) : 0;
            slots.push_back({scalar, advance, found->second->advance, kerning});
            slot_drawing.push_back(drawing->second);
            advance += std::int64_t{found->second->advance} + kerning;
        }
    }

    std::vector<ProofSlot> slots;
    std::int64_t advance = 0;
    std::vector<Drawing> drawings;
    std::vector<std::size_t> slot_drawing; // index into drawings

    const Drawing &drawing(std::size_t slot) const { return drawings[slot_drawing[slot]]; }
    int ascent() const { return options_.ascent; }
    int descent() const { return options_.descent; }

    // The advances, the metrics and all ink.
    Bounds bounds() const {
        Bounds b{};
        b.add(static_cast<double>(advance), options_.descent);
        b.add(0.0, options_.ascent);
        for (std::size_t i = 0; i < slots.size(); ++i) {
            const double x = static_cast<double>(slots[i].x);
            b.add(x, 0.0);
            b.add(x + slots[i].advance, 0.0);
            if (const auto &d = drawing(i); d.segments > 0) {
                b.add(x + d.bounds.min_x, d.bounds.min_y);
                b.add(x + d.bounds.max_x, d.bounds.max_y);
            }
        }
        return b;
    }

    // The origins of the letters and the end of the line, without repeats.
    std::vector<std::int64_t> stops() const {
        std::vector<std::int64_t> out;
        for (const auto &slot : slots)
            out.push_back(slot.x);
        out.push_back(advance);
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

  private:
    const TypefaceOptions &options_;
    const std::stop_token &stop_;
    std::unordered_map<std::uint32_t, const Letter *> letters_;
    std::unordered_map<std::uint64_t, int> kerning_;
    std::unordered_map<std::uint32_t, std::size_t> drawing_of_;
    std::size_t unique_segments_ = 0;

    static std::uint64_t pair(std::uint32_t left, std::uint32_t right) { return std::uint64_t{left} << 32 | right; }

    int kerning_between(std::uint32_t left, std::uint32_t right) const {
        const auto found = kerning_.find(pair(left, right));
        return found == kerning_.end() ? 0 : found->second;
    }

    void index(const FontDesign &design) {
        std::size_t visited = 0;
        const auto poll = [&] {
            if ((visited++ & 255) == 0)
                check_stop(stop_);
        };
        for (const auto &letter : design.letters) {
            poll();
            if (!detail::is_scalar(letter.scalar))
                throw std::invalid_argument("invalid letter scalar");
            if (letter.advance > 65535)
                throw std::invalid_argument("advance out of uint16 range");
            if (!letters_.emplace(letter.scalar, &letter).second)
                throw std::invalid_argument("duplicate letter scalar");
        }
        for (const auto &kern : design.kerning) {
            poll();
            if (!detail::is_scalar(kern.left) || !detail::is_scalar(kern.right))
                throw std::invalid_argument("invalid kerning scalar");
            if (kern.adjustment < -32768 || kern.adjustment > 32767)
                throw std::invalid_argument("kerning out of int16 range");
            if (!kerning_.emplace(pair(kern.left, kern.right), kern.adjustment).second)
                throw std::invalid_argument("duplicate kerning pair");
        }
    }

    Drawing draw(const Outline &outline) {
        if (outline.units_per_em != options_.units_per_em)
            throw std::invalid_argument("mismatched outline units_per_em");
        if (outline.frame != "glyph-origin-x-right-y-up")
            throw std::invalid_argument("unsupported outline frame");
        Drawing out;
        for (const Contour &contour : outline.contours) {
            if (contour.empty())
                throw std::invalid_argument("empty contour");
            auto &path = out.paths.emplace_back();
            for (std::size_t i = 0; i < contour.size(); ++i) {
                if ((i & 63) == 0)
                    check_stop(stop_);
                const Segment &segment = contour[i], &next = contour[(i + 1) % contour.size()];
                if (segment.size() < 2 || segment.size() > 4)
                    throw std::invalid_argument("invalid segment degree");
                if (next.empty() || segment.back() != next.front())
                    throw std::invalid_argument("open contour");
                if (++unique_segments_ > kMaxUniqueSegments)
                    throw std::runtime_error("unique segment limit exceeded");
                out.add(path, segment);
            }
        }
        return out;
    }
};

// The size of the image and where the line sits in it.
struct Placement {
    int width, height;
    double scale;              // pixels per font unit
    double origin, baseline; // of the text, in pixels from the top left
};

Placement place(const Bounds &b, unsigned ppem, unsigned units_per_em) {
    const double content_width = std::max(1.0, b.max_x - b.min_x), content_height = std::max(1.0, b.max_y - b.min_y);
    double scale = static_cast<double>(ppem) / units_per_em;
    double pad = std::clamp(std::round(ppem * 0.125), 4.0, 16.0);
    const double room = kMaxDim - 2.0 * pad;
    scale *= std::min({1.0, room / (content_width * scale), room / (content_height * scale)});
    const auto pixels = [&](double content) {
        return std::clamp(static_cast<int>(std::ceil(content * scale + 2.0 * pad)), 1, kMaxDim);
    };
    int width = pixels(content_width), height = pixels(content_height);
    while (std::int64_t{width} * height > kMaxPixels) {
        const double shrink = std::sqrt(static_cast<double>(kMaxPixels) / (static_cast<double>(width) * height)) * 0.99;
        scale *= shrink;
        pad = std::max(2.0, pad * shrink);
        width = pixels(content_width);
        height = pixels(content_height);
    }
    return {width, height, scale,
            0.5 * (width - (b.max_x - b.min_x) * scale) - b.min_x * scale,
            0.5 * (height - (b.max_y - b.min_y) * scale) + b.max_y * scale};
}

std::vector<std::uint8_t> render_png(const TextLine &line, const Placement &at, bool guides,
                                     const std::stop_token &stop) {
    std::vector<EdgeList> flat;
    for (const auto &d : line.drawings) {
        check_stop(stop);
        flat.push_back(flatten(d.paths, d.bounds.min_x, d.bounds.max_x, at.scale, at.baseline));
    }
    std::size_t total_edges = 0;
    for (const auto i : line.slot_drawing)
        total_edges += flat[i].edges.size();
    if (total_edges > kMaxTotalEdges)
        throw std::runtime_error("total edge limit exceeded");

    Canvas canvas(at.width, at.height);
    const auto column = [&](std::int64_t x) { return static_cast<double>(x) * at.scale + at.origin; };
    if (guides) {
        for (const auto x : line.stops())
            canvas.vertical_line(column(x), 0.88f);
        canvas.horizontal_line(at.baseline - line.ascent() * at.scale, 0.84f);
        canvas.horizontal_line(at.baseline - line.descent() * at.scale, 0.84f);
        canvas.horizontal_line(at.baseline, 0.72f);
    }
    for (std::size_t i = 0; i < line.slots.size(); ++i) {
        check_stop(stop);
        canvas.fill(flat[line.slot_drawing[i]], column(line.slots[i].x), stop);
    }
    return encode_gray_png(static_cast<unsigned>(at.width), static_cast<unsigned>(at.height), canvas.pixels());
}

// SVG text with numbers of at most three decimals.
class SvgWriter {
  public:
    SvgWriter &operator<<(std::string_view text) {
        text_ += text;
        return *this;
    }
    SvgWriter &operator<<(int value) {
        append(value);
        return *this;
    }
    SvgWriter &operator<<(double value) {
        auto thousandths = static_cast<std::int64_t>(std::llround(value * 1000.0));
        if (thousandths < 0) {
            text_ += '-';
            thousandths = -thousandths;
        }
        append(thousandths / 1000);
        if (const auto rest = static_cast<int>(thousandths % 1000)) {
            text_ += '.';
            for (const int digit : {rest / 100, rest / 10 % 10, rest % 10})
                text_ += static_cast<char>('0' + digit);
            text_.resize(text_.find_last_not_of('0') + 1);
        }
        return *this;
    }

    void require_room() const {
        if (text_.size() > kMaxSvgBytes)
            throw std::runtime_error("svg size limit exceeded");
    }
    std::string take() && { return std::move(text_); }

  private:
    std::string text_;

    void append(std::int64_t value) {
        char digits[24];
        const auto end = std::to_chars(std::begin(digits), std::end(digits), value).ptr;
        text_.append(digits, end);
    }
};

void draw_path(SvgWriter &svg, const Path &path, double x) {
    const auto point = [&](Vec2 p) { svg << x + p.x << " " << -p.y; };
    svg << "M";
    point(path[0].p[0]);
    for (const Curve &s : path) {
        svg << (s.n == 2 ? " L" : s.n == 3 ? " Q" : " C");
        for (std::size_t i = 1; i < s.n; ++i) {
            if (i > 1)
                svg << " ";
            point(s.p[i]);
        }
    }
    svg << " Z";
}

// The same picture in font units with y down.
std::string render_svg(const TextLine &line, const Placement &at, bool guides, const std::stop_token &stop) {
    const double left = -at.origin / at.scale, top = -at.baseline / at.scale;
    const double width = at.width / at.scale, height = at.height / at.scale;
    SvgWriter svg;
    svg << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << at.width << "\" height=\"" << at.height
        << "\" viewBox=\"" << left << " " << top << " " << width << " " << height
        << "\"><rect x=\"" << left << "\" y=\"" << top << "\" width=\"" << width << "\" height=\"" << height
        << "\" fill=\"#ffffff\"/>";
    if (guides) {
        const auto rule = [&](double x1, double y1, double x2, double y2, std::string_view color) {
            svg << "<line x1=\"" << x1 << "\" y1=\"" << y1 << "\" x2=\"" << x2 << "\" y2=\"" << y2
                << "\" stroke=\"" << color << "\"/>";
        };
        const auto horizontal = [&](double y, std::string_view color) { rule(left, y, left + width, y, color); };
        svg << "<g fill=\"none\" stroke-width=\"" << 1.0 / at.scale << "\">";
        for (const auto stop_x : line.stops()) {
            const auto x = static_cast<double>(stop_x);
            rule(x, top, x, top + height, "#dddddd");
        }
        horizontal(-line.ascent(), "#cccccc");
        horizontal(-line.descent(), "#cccccc");
        horizontal(0.0, "#999999");
        svg << "</g>";
    }
    svg << "<g fill=\"#000000\" fill-rule=\"nonzero\">";
    for (std::size_t i = 0; i < line.slots.size(); ++i) {
        check_stop(stop);
        const auto &paths = line.drawing(i).paths;
        if (paths.empty())
            continue;
        svg << "<path d=\"";
        for (std::size_t k = 0; k < paths.size(); ++k) {
            if (k > 0)
                svg << " ";
            draw_path(svg, paths[k], static_cast<double>(line.slots[i].x));
            svg.require_room();
        }
        svg << "\"/>";
    }
    svg << "</g></svg>";
    svg.require_room();
    return std::move(svg).take();
}

} // namespace

Proof proof(const FontDesign &design, std::span<const std::uint32_t> scalars, unsigned ppem, bool guides,
            std::stop_token stop) {
    check_stop(stop);
    if (scalars.empty() || scalars.size() > kMaxScalars)
        throw std::invalid_argument("scalars count must be in 1..96");
    if (ppem < kMinPpem || ppem > kMaxPpem)
        throw std::invalid_argument("ppem must be in 12..192");
    const auto &o = design.options;
    if (o.units_per_em == 0 || o.units_per_em > 32768)
        throw std::invalid_argument("invalid units_per_em");
    if (o.ascent <= o.descent || o.ascent < -32768 || o.ascent > 32768 || o.descent < -32768 || o.descent > 32768)
        throw std::invalid_argument("invalid vertical metrics");
    if (design.letters.size() > kMaxLetters || design.kerning.size() > kMaxKerningPairs)
        throw std::runtime_error("design table size limit exceeded");

    const TextLine line(design, scalars, stop);
    const auto at = place(line.bounds(), ppem, o.units_per_em);
    Proof out;
    out.slots = line.slots;
    out.advance = line.advance;
    out.png = render_png(line, at, guides, stop);
    out.svg = render_svg(line, at, guides, stop);
    return out;
}

} // namespace glyphometry::mcp
