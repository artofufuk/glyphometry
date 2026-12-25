#include "design.hpp"
#include "unicode.hpp"
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/typeface.hpp>
#include <glyphometry/variation_join.hpp>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace glyphometry::mcp {

void check(bool valid, const char *message) {
    if (!valid)
        throw std::invalid_argument(message);
}

void fields(const j::object &o, Fields required, Fields optional) {
    std::size_t known = required.size();
    for (const char *key : required)
        if (!o.if_contains(key))
            throw std::invalid_argument(std::string("Missing field ") + key);
    for (const char *key : optional)
        known += o.if_contains(key) != nullptr;
    check(o.size() == known, "Unexpected field");
}

const j::array &array(const j::value &v, std::size_t min, std::size_t max) {
    check(v.is_array() && v.as_array().size() >= min && v.as_array().size() <= max,
          "Expected an array within the declared size limits");
    return v.as_array();
}

const j::object &object(const j::value &v) {
    check(v.is_object(), "Expected an object");
    return v.as_object();
}

std::string string(const j::value &v) {
    check(v.is_string() && v.as_string().size() <= 120, "Expected a short string");
    return {v.as_string().data(), v.as_string().size()};
}

double number(const j::value &v, int min, int max, int scale) {
    check(v.is_number(), "Expected a number");
    const auto x = v.to_number<double>();
    check(std::isfinite(x) && x >= min && x <= max && std::trunc(x * scale) == x * scale,
          "Number outside the specified range or grid");
    return x;
}

unsigned index(const j::value &v, int max) {
    return static_cast<unsigned>(number(v, 0, max));
}

unsigned scalar(const j::value &v) {
    const auto cp = index(v, 0x10ffff);
    check(!detail::is_surrogate(cp), "Surrogates are not Unicode scalars");
    return cp;
}

std::string label(unsigned cp) {
    std::ostringstream out;
    out << "U+" << std::hex << std::uppercase << std::setw(4) << std::setfill('0') << cp;
    return out.str();
}

Contour contour(const j::value &path, std::size_t &left) {
    const auto &commands = array(path, 2, 4097);
    const auto point = [](const j::array &a, std::size_t i) -> Point {
        return {Rational(number(a[i], -32768, 32767, 64)), Rational(number(a[i + 1], -32768, 32767, 64))};
    };
    const auto start = point(array(commands[0], 2, 2), 0);
    Point current = start;
    Contour result;
    for (std::size_t i = 1; i < commands.size(); ++i) {
        check(left > 0, "More than 4096 source segments");
        --left;
        const auto &a = array(commands[i], 2, 6);
        check(a.size() % 2 == 0, "Expected coordinate pairs");
        auto &segment = result.emplace_back(Segment{current});
        for (std::size_t k = 0; k < a.size(); k += 2)
            segment.push_back(point(a, k));
        current = segment.back();
    }
    if (current != start) {
        check(left > 0, "More than 4096 source segments");
        --left;
        result.push_back({current, start});
    }
    return result;
}

// Absolute handles in page coordinates. Apply the same affine map to
// all three positions before pairing adjacent nodes, including the wrap.
std::vector<Contour> drawing(const j::object &source, std::size_t &left) {
    fields(source, {"origin", "unitsPerPoint", "yDown", "paths"});
    auto coordinate = [](const j::value &v) {
        check(v.is_number(), "Expected a page coordinate");
        const auto x = v.to_number<double>();
        check(std::isfinite(x) && std::abs(x) <= 1000000, "Page coordinate outside range");
        return Rational(x);
    };
    const auto &origin = array(source.at("origin"), 2, 2);
    const auto x = coordinate(origin[0]), y = coordinate(origin[1]);
    const Rational scale(number(source.at("unitsPerPoint"), 0, 16384, 65536));
    check(scale > 0 && source.at("yDown").is_bool(), "Expected positive scale and boolean yDown");
    const Rational sy = source.at("yDown").as_bool() ? -scale : scale;
    const auto map = [&](const j::value &v) -> Point {
        const auto &p = array(v, 2, 2);
        return {(coordinate(p[0]) - x) * scale, (coordinate(p[1]) - y) * sy};
    };
    struct Node { Point position, incoming, outgoing; };
    std::vector<Contour> contours;
    for (const auto &value : array(source.at("paths"), 1, 64)) {
        const auto &path = object(value);
        fields(path, {"closed", "pathPoints"}, {"reverse"});
        check(path.at("closed").is_bool() && path.at("closed").as_bool(), "Expected a closed drawing path");
        const auto &points = array(path.at("pathPoints"), 2, left);
        left -= points.size();
        std::vector<Node> nodes;
        for (const auto &p : points) {
            const auto &node = object(p);
            fields(node, {"anchor", "leftDirection", "rightDirection"});
            nodes.push_back({map(node.at("anchor")), map(node.at("leftDirection")), map(node.at("rightDirection"))});
        }
        auto &c = contours.emplace_back();
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const auto &a = nodes[i], &b = nodes[(i + 1) % nodes.size()];
            if (a.outgoing == a.position && b.incoming == b.position)
                c.push_back({a.position, b.position});
            else
                c.push_back({a.position, a.outgoing, b.incoming, b.position});
        }
        if (const auto *reverse = path.if_contains("reverse")) {
            check(reverse->is_bool(), "Expected boolean reverse");
            if (reverse->as_bool()) {
                std::reverse(c.begin(), c.end());
                for (auto &s : c)
                    std::reverse(s.begin(), s.end());
            }
        }
    }
    return contours;
}

Letter read_letter(const j::object &g, unsigned upem, std::size_t &left) {
    fields(g, {"codepoint", "advance"}, {"contours", "drawing"});
    check(g.size() == 3, "Provide exactly one of contours or drawing");
    Letter letter;
    letter.scalar = scalar(g.at("codepoint"));
    letter.advance = index(g.at("advance"));
    letter.outline.units_per_em = upem;
    if (const auto *page = g.if_contains("drawing"))
        letter.outline.contours = drawing(object(*page), left);
    else
        for (const auto &path : array(g.at("contours"), 0, 64))
            letter.outline.contours.push_back(contour(path, left));
    return letter;
}

FontDesign read_design(const j::object &args, bool allow_empty) {
    fields(args, {"family", "postscriptName", "unitsPerEm", "ascent", "descent", "tolerance", "glyphs"},
           {"kerning", "anchors"});
    FontDesign d;
    d.options = {string(args.at("family")), string(args.at("postscriptName")),
        index(args.at("unitsPerEm"), 16384), static_cast<int>(number(args.at("ascent"), 1, 32767)),
        static_cast<int>(number(args.at("descent"), -32768, 0)), Rational(number(args.at("tolerance"), 0, 16384, 64))};
    std::size_t left = 4096;
    for (const auto &v : array(args.at("glyphs"), allow_empty ? 0 : 1, 256))
        d.letters.push_back(read_letter(object(v), d.options.units_per_em, left));
    if (const auto *pairs = args.if_contains("kerning")) {
        for (const auto &v : array(*pairs, 0, 4096)) {
            const auto &pair = object(v);
            fields(pair, {"left", "right", "adjustment"});
            d.kerning.push_back({scalar(pair.at("left")), scalar(pair.at("right")),
                                 static_cast<int>(number(pair.at("adjustment"), -32768, 32767))});
        }
    }
    if (const auto *anchors = args.if_contains("anchors")) {
        check(allow_empty, "Named anchors require open_design or run_recipe");
        for (const auto &v : array(*anchors, 0, 4096)) {
            const auto &anchor = object(v);
            fields(anchor, {"codepoint", "name", "x", "y"});
            d.anchors.push_back({scalar(anchor.at("codepoint")), string(anchor.at("name")),
                {Rational(number(anchor.at("x"), -32768, 32767, 64)), Rational(number(anchor.at("y"), -32768, 32767, 64))}});
        }
    }
    return d;
}

Report build(const FontDesign &design, std::stop_token stop) {
    const auto &options = design.options;
    auto font = compile_design(design, stop);
    std::ostringstream md;
    md << "# font transfer report\n\n~~~\n" << options.postscript_name << "   TrueType Regular\n"
       << "sha256 " << font.sha256 << "\nunits per em " << options.units_per_em
       << "   ascent " << options.ascent << "   descent " << options.descent
       << "   tolerance " << options.tolerance << "\n~~~\n\n"
       << "Areas are signed winding integrals in design units squared. Peak and mean use squared "
          "Euclidean distance at corresponding parameters. Each original segment has equal weight "
          "in the mean. The witness attains the lower bound. Indices start at zero.\n\n"
       << "The fill bound limits the area where nonzero-fill membership changes, including overlaps. "
          "Checks cover the reopened outlines and their orientation. They do not establish "
          "non-intersection, hinting quality or text shaping.\n\n~~~\n";
    j::array rows;
    for (const auto &r : font.letters) {
        const auto &e = r.error;
        j::object row{{"codepoint", r.scalar}, {"gid", rows.size() + 1}, {"advance", r.advance},
            {"segments", r.segments}, {"pieces", r.pieces}, {"stored", r.stored}, {"implied", r.implied},
            {"sourceArea", r.source_area.str()}, {"outputArea", r.output_area.str()},
            {"fillChangeUpper", r.fill_change_upper.str()},
            {"peakSquared", j::array{e.lower2.str(), e.upper2.str()}}, {"meanSquared", e.mean2.str()}};
        md << label(r.scalar) << "   gid " << rows.size() + 1 << "   advance " << r.advance
           << "\n  segments " << r.segments << " -> " << r.pieces << "   stored " << r.stored
           << "   implied " << r.implied << "\n  area " << r.source_area << " -> " << r.output_area
           << "   change " << r.output_area - r.source_area << "\n  fill change <= " << r.fill_change_upper
           << "\n  peak squared [" << e.lower2 << ", "
           << e.upper2 << "]   mean squared " << e.mean2 << '\n';
        if (e.lower2 > 0) {
            row["witness"] = j::object{{"contour", e.contour}, {"segment", e.segment}, {"t", e.parameter.str()}};
            md << "  witness   contour " << e.contour << "   segment " << e.segment << "   t " << e.parameter << '\n';
        }
        rows.push_back(std::move(row));
    }
    md << "~~~\n";
    return {{{"sha256", font.sha256}, {"size", font.bytes.size()}, {"kerningPairs", design.kerning.size()}, {"family", options.family},
             {"postscriptName", options.postscript_name}, {"unitsPerEm", options.units_per_em},
             {"ascent", options.ascent}, {"descent", options.descent}, {"tolerance", options.tolerance.str()},
             {"glyphs", std::move(rows)}}, md.str(), std::move(font.bytes)};
}

Report inventory(const Fonts &fonts) {
    j::array rows;
    for (const auto &[alias, font] : fonts) {
        j::object row{{"font", alias}, {"sha256", font.sha256()}, {"unitsPerEm", font.units_per_em()},
                      {"glyphCount", font.glyph_count()}, {"variable", font.is_variable()}};
        if (font.is_variable()) {
            try {
                VariableFont model(font);
                j::array axes;
                for (const auto &axis : model.space().axes())
                    axes.push_back(j::object{{"tag", axis.tag}, {"minimum", axis.minimum.str()},
                        {"default", axis.default_value.str()}, {"maximum", axis.maximum.str()}});
                row["axes"] = std::move(axes);
            } catch (const Unsupported &) {
                row["axes"] = nullptr;
            }
        }
        rows.push_back(std::move(row));
    }
    return {{{"fonts", std::move(rows)}}, {}, {}};
}

const Font &lookup(const Fonts &fonts, const j::object &args) {
    const auto it = fonts.find(string(args.at("font")));
    check(it != fonts.end(), "Unknown font alias. Use list_fonts.");
    return it->second;
}

Rational axis_value(const VariationAxis &axis, const j::value &v) {
    Rational value(number(v, -32768, 32768, 65536));
    check(value >= axis.minimum && value <= axis.maximum, "Axis value outside font range");
    return value;
}

using Location = std::map<std::string, Rational>;

void metrics(j::object &row, std::ostringstream &md, const Outline &outline, const Rational &advance) {
    const auto m = winding_moments(outline);
    std::array<std::size_t, 3> counts{};
    for (const auto &c : outline.contours)
        for (const auto &s : c)
            ++counts.at(s.size() - 2);
    row["advance"] = advance.str();
    row["contours"] = outline.contours.size();
    row["lines"] = counts[0];
    row["quadratics"] = counts[1];
    row["cubics"] = counts[2];
    row["signedArea"] = m.area.str();
    row["windingMoments"] = j::object{{"x", m.moment_x.str()}, {"y", m.moment_y.str()},
        {"xx", m.moment_xx.str()}, {"xy", m.moment_xy.str()}, {"yy", m.moment_yy.str()}};
    md << "   advance " << advance << "\n  contours " << outline.contours.size() << "   lines " << counts[0]
       << "   quadratics " << counts[1] << "   cubics " << counts[2] << "\n  signed area " << m.area;
    if (m.area != 0) {
        const Point p{m.moment_x / m.area, m.moment_y / m.area};
        row["windingCentroid"] = j::array{p.x.str(), p.y.str()};
        md << "   winding centroid (" << p.x << ", " << p.y << ")";
    }
    md << "\n  moments x y xx xy yy   " << m.moment_x << " " << m.moment_y << " " << m.moment_xx
       << " " << m.moment_xy << " " << m.moment_yy << '\n';
    if (const auto b = bounds(outline)) {
        row["bounds"] = j::array{b->xmin.str(), b->ymin.str(), b->xmax.str(), b->ymax.str()};
        row["boundsExact"] = b->exact;
        md << "  " << (b->exact ? "exact" : "outer") << " box   " << b->xmin << " " << b->ymin
           << " " << b->xmax << " " << b->ymax << '\n';
    }
}

Report document(const Fonts &fonts, const j::object &args, std::stop_token stop) {
    fields(args, {"font", "codepoints"}, {"location"});
    const auto &font = lookup(fonts, args);
    const auto &points = array(args.at("codepoints"), 1, 64);
    const auto *v = args.if_contains("location");
    const j::object empty;
    const auto &requested = v ? object(*v) : empty;
    Location location;
    std::optional<VariableFont> model;
    j::object coordinates;
    if (!requested.empty()) {
        check(font.is_variable(), "A location needs a variable font");
        model.emplace(font);
        for (const auto &axis : model->space().axes()) {
            const auto *value = requested.if_contains(axis.tag);
            if (value)
                location.emplace(axis.tag, axis_value(axis, *value));
            coordinates[axis.tag] = (value ? location.at(axis.tag) : axis.default_value).str();
        }
        check(requested.size() == location.size(), "Unknown axis");
    }

    std::ostringstream md;
    md << "# outline measurements\n\n~~~\n" << string(args.at("font")) << "   units per em " << font.units_per_em()
       << "\nsha256 " << font.sha256() << "\nlocation " << (model ? j::serialize(coordinates) : "default")
       << "\n~~~\n\nUnhinted design units. Boxes list xmin ymin xmax ymax. Each outer side is within "
          "1/1024 unit of its extremum. Winding integrals count overlapping regions with multiplicity. "
          "A centroid requires nonzero signed area.\n\n~~~\n";
    j::array rows;
    std::size_t left = 16384;
    for (const auto &entry : points) {
        if (stop.stop_requested())
            throw std::runtime_error("Report cancelled");
        const unsigned cp = scalar(entry);
        j::object row{{"codepoint", cp}};
        md << label(cp);
        if (const auto gid = font.glyph_id(cp)) {
            row["gid"] = *gid;
            md << "   gid " << *gid;
            const auto outline = model ? model->outline(*gid, location) : font.outline(*gid);
            for (const auto &c : outline.contours) {
                check(c.size() <= left, "Report exceeds 16384 segments");
                left -= c.size();
            }
            metrics(row, md, outline, model ? model->advance(*gid, location) : Rational(font.default_advance(*gid)));
        } else {
            row["gid"] = nullptr;
            md << "   unmapped\n";
        }
        rows.push_back(std::move(row));
    }
    md << "~~~\n";
    return {{{"font", args.at("font")}, {"sha256", font.sha256()}, {"unitsPerEm", font.units_per_em()},
        {"location", std::move(coordinates)}, {"glyphs", std::move(rows)}}, md.str(), {}};
}

const char *decision(JoinDecision d) {
    switch (d) {
    case JoinDecision::mergeable: return "mergeable";
    case JoinDecision::not_subdivision: return "not_subdivision";
    case JoinDecision::parameter_mismatch: return "parameter_mismatch";
    case JoinDecision::inconclusive: return "inconclusive";
    }
    throw std::logic_error("Unknown decision");
}

Report join(const Fonts &fonts, const j::object &args, std::stop_token stop) {
    fields(args, {"font", "codepoint", "contour", "seam"}, {"ranges"});
    const auto &font = lookup(fonts, args);
    const auto cp = scalar(args.at("codepoint"));
    const auto gid = font.glyph_id(cp);
    check(gid.has_value(), "Unmapped codepoint");
    check(font.is_variable(), "Expected a variable font");
    const auto c = index(args.at("contour")), seam = index(args.at("seam"));
    const VariableFont model(font);
    const auto &space = model.space();
    const auto *ranges = args.if_contains("ranges");
    const j::object empty;
    const auto &request = ranges ? object(*ranges) : empty;
    std::vector<Rational> lo, hi;
    std::size_t used = 0;
    j::object user_box;
    for (const auto &axis : space.axes()) {
        if (const auto *value = request.if_contains(axis.tag)) {
            const auto &range = array(*value, 2, 2);
            lo.push_back(axis_value(axis, range[0]));
            hi.push_back(axis_value(axis, range[1]));
            check(lo.back() <= hi.back(), "Reversed axis range");
            ++used;
        } else {
            lo.push_back(axis.minimum);
            hi.push_back(axis.maximum);
        }
        user_box[axis.tag] = j::array{lo.back().str(), hi.back().str()};
    }
    check(used == request.size(), "Unknown axis");
    check(space.independent(), "User ranges need axes without cross-axis avar adjustments");
    const auto a = space.normalize(lo), b = space.normalize(hi);
    std::vector<MeasureInterval> box;
    for (std::size_t i = 0; i < a.size(); ++i)
        box.push_back({a[i], b[i]});
    const auto proof = variation_join(model.glyph(*gid), box, c, seam, 4096, {}, stop);
    check(proof.stop_reason != StopReason::invalid_outline, "Invalid contour or seam");
    j::object out{{"font", args.at("font")}, {"sha256", font.sha256()}, {"codepoint", cp}, {"gid", *gid},
                  {"contour", c}, {"seam", seam}, {"ranges", std::move(user_box)},
                  {"decision", decision(proof.decision)}, {"checked", proof.checked}, {"vertices", proof.vertices}};
    if (proof.parameter)
        out["parameter"] = proof.parameter->str();
    const auto describe = [&](const std::vector<Rational> &point) {
        j::object axes;
        for (std::size_t i = 0; i < point.size(); ++i) {
            const auto u = space.preimage(i, point[i]);
            axes[space.axes()[i].tag] = j::object{{"normalized", point[i].str()},
                {"user", j::array{std::max(lo[i], u.lower).str(), std::min(hi[i], u.upper).str()}}};
        }
        return axes;
    };
    if (!proof.witness.empty())
        out["witness"] = describe(proof.witness);
    if (!proof.reference.empty())
        out["reference"] = describe(proof.reference);
    return {std::move(out), {}, {}};
}

Report run(const Fonts &fonts, std::string_view name, const j::object &args, std::stop_token stop) {
    if (name == "list_fonts") {
        fields(args, {});
        return inventory(fonts);
    }
    if (name == "build_font")
        return build(read_design(args, false), stop);
    if (name == "document_font")
        return document(fonts, args, stop);
    if (name == "check_join")
        return join(fonts, args, stop);
    throw std::invalid_argument("Unknown tool");
}
} // namespace glyphometry::mcp
