#include "design.hpp"
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/unsubdivide.hpp>
#include <glyphometry/variable.hpp>
#include <algorithm>

namespace glyphometry::mcp {
namespace {
template<class D>
auto find_letter(D &d, unsigned cp) {
    return std::find_if(d.letters.begin(), d.letters.end(), [&](const auto &g) { return g.scalar == cp; });
}

Letter &target(FontDesign &d, const j::object &a) {
    const auto cp = scalar(a.at("codepoint"));
    auto it = find_letter(d, cp);
    if (it == d.letters.end())
        throw std::invalid_argument("No drawing for " + label(cp));
    return *it;
}

Rational coord(const j::value &v) {
    return Rational(number(v, -32768, 32767, 64));
}

Point point(const j::object &a) {
    return {coord(a.at("x")), coord(a.at("y"))};
}

int rounded(const Rational &x) {
    // Nearest integer, ties toward positive infinity.
    Rational shifted = x + Rational(1, 2);
    auto n = numerator(shifted), d = denominator(shifted);
    return (n / d).convert_to<int>() - (n < 0 && n % d != 0);
}

void snap(Outline &outline) {
    for (auto &c : outline.contours)
        for (auto &s : c)
            for (auto &p : s) {
                check(p.x >= -32768 && p.x <= 32767 && p.y >= -32768 && p.y <= 32767, "Coordinate overflow");
                p = {Rational(rounded(64 * p.x), 64), Rational(rounded(64 * p.y), 64)};
            }
}

void budget(const FontDesign &d) {
    check(d.letters.size() <= 256 && d.anchors.size() <= 4096 && d.kerning.size() <= 4096, "Design capacity exceeded");
    std::size_t left = 4096;
    for (const auto &g : d.letters) {
        check(g.outline.contours.size() <= 64, "Too many contours");
        for (const auto &c : g.outline.contours) {
            check(c.size() <= left, "Too many segments");
            left -= c.size();
        }
    }
}

void import_text(FontDesign &d, const j::object &a, const Fonts &fonts, std::stop_token stop) {
    fields(a, {"op", "font", "text"}, {"location"});
    const auto &font = lookup(fonts, a);
    std::optional<VariableFont> variable;
    std::map<std::string, Rational> location;
    if (const auto *v = a.if_contains("location")) {
        const auto &tags = object(*v);
        check(font.is_variable(), "Axis coordinates need a variable font");
        variable.emplace(font);
        for (const auto &axis : variable->space().axes())
            if (const auto *value = tags.if_contains(axis.tag))
                location.emplace(axis.tag, axis_value(axis, *value));
        check(location.size() == tags.size(), "Unknown axis tag");
    }
    const Rational scale(d.options.units_per_em, font.units_per_em());
    std::set<unsigned> seen;
    for (unsigned cp : scalars(a.at("text"))) {
        if (stop.stop_requested())
            throw std::runtime_error("Import cancelled");
        if (!seen.insert(cp).second)
            continue;
        check(find_letter(d, cp) == d.letters.end(), "Import would overwrite a glyph");
        const auto gid = font.glyph_id(cp);
        if (!gid)
            throw std::invalid_argument("Unmapped " + label(cp));
        auto outline = variable ? variable->outline(*gid, location) : font.outline(*gid);
        const auto width = variable ? variable->advance(*gid, location) : Rational(font.default_advance(*gid));
        check(width >= 0 && width * scale <= 65535, "Imported advance out of range");
        check(outline.contours.size() <= 64, "Imported contour limit");
        d.letters.push_back({cp, static_cast<unsigned>(rounded(width * scale)), std::move(outline)});
        budget(d);
        auto &dest = d.letters.back().outline;
        dest = transformed(dest, {scale, 0, 0, scale, 0, 0});
        dest.units_per_em = d.options.units_per_em;
        snap(dest);
    }
}

Point anchor(const FontDesign &d, unsigned cp, const std::string &name) {
    for (const auto &item : d.anchors)
        if (item.scalar == cp && item.name == name)
            return item.position;
    throw std::invalid_argument("Missing attachment anchor on " + label(cp));
}

void move(Point &p, const Point &delta) {
    p.x += delta.x;
    p.y += delta.y;
}

void nodes(Letter &g, const std::string &op, const j::object &a) {
    if (op == "reverse" || op == "delete_contour")
        fields(a, {"op", "codepoint", "contour"});
    else if (op == "move_node")
        fields(a, {"op", "codepoint", "contour", "segment", "x", "y"});
    else if (op == "control")
        fields(a, {"op", "codepoint", "contour", "segment", "control", "x", "y"});
    else if (op == "split")
        fields(a, {"op", "codepoint", "contour", "segment", "t"});
    else
        throw std::invalid_argument("Unknown edit operation");
    const auto k = index(a.at("contour"));
    auto &paths = g.outline.contours;
    check(k < paths.size(), "Invalid contour index");
    auto &c = paths[k];
    if (op == "reverse") {
        std::reverse(c.begin(), c.end());
        for (auto &s : c)
            std::reverse(s.begin(), s.end());
    } else if (op == "delete_contour") {
        paths.erase(paths.begin() + k);
    } else {
        const auto i = index(a.at("segment"));
        check(i < c.size(), "Invalid segment index");
        auto &s = c[i];
        if (op == "move_node") {
            auto &prev = c[(i + c.size() - 1) % c.size()];
            const Point p = point(a);
            const Point delta{p.x - s.front().x, p.y - s.front().y};
            s.front() = prev.back() = p;
            if (s.size() > 2)
                move(s[1], delta);
            if (prev.size() > 2 && (&prev != &s || s.size() != 3))
                move(prev[prev.size() - 2], delta);
        } else if (op == "control") {
            const auto j = index(a.at("control"));
            check(j + 2 < s.size(), "Invalid zero-based control index");
            s[j + 1] = point(a);
        } else {
            const auto t = Rational(number(a.at("t"), 0, 1, 65536));
            check(t > 0 && t < 1, "Cut must be internal");
            auto halves = split(s, t);
            s = std::move(halves.first);
            c.insert(c.begin() + i + 1, std::move(halves.second));
        }
    }
}

void draw(FontDesign &d, const j::object &a) {
    fields(a, {"op", "glyph"}, {"replace"});
    std::size_t left = 4096;
    auto g = read_letter(object(a.at("glyph")), d.options.units_per_em, left);
    auto it = find_letter(d, g.scalar);
    const auto *replace = a.if_contains("replace");
    check(!replace || replace->is_bool(), "Expected boolean replace");
    if (it == d.letters.end())
        d.letters.push_back(std::move(g));
    else {
        check(replace && replace->as_bool(), "Set replace to overwrite a drawing");
        *it = std::move(g);
    }
}

void operation(FontDesign &d, const j::object &a, const Fonts &fonts, std::stop_token stop) {
    check(a.if_contains("op"), "Missing edit op");
    const auto op = string(a.at("op"));
    if (op == "rename") {
        fields(a, {"op", "family", "postscriptName"});
        d.options.family = string(a.at("family"));
        d.options.postscript_name = string(a.at("postscriptName"));
        return;
    }
    if (op == "metrics") {
        fields(a, {"op"}, {"ascent", "descent", "tolerance"});
        check(a.size() > 1, "Specify at least one metric");
        if (const auto *v = a.if_contains("ascent"))
            d.options.ascent = static_cast<int>(number(*v, 1, 32767));
        if (const auto *v = a.if_contains("descent"))
            d.options.descent = static_cast<int>(number(*v, -32768, 0));
        if (const auto *v = a.if_contains("tolerance"))
            d.options.tolerance = Rational(number(*v, 0, 16384, 64));
        return;
    }
    if (op == "draw")
        return draw(d, a);
    if (op == "import")
        return import_text(d, a, fonts, stop);
    if (op == "kern") {
        fields(a, {"op", "left", "right", "adjustment"});
        const auto l = scalar(a.at("left")), r = scalar(a.at("right"));
        (void)letter(d, l);
        (void)letter(d, r);
        const int value = static_cast<int>(number(a.at("adjustment"), -32768, 32767));
        std::erase_if(d.kerning, [&](const auto &p) { return p.left == l && p.right == r; });
        if (value)
            d.kerning.push_back({l, r, value});
        return;
    }
    check(a.if_contains("codepoint"), "Missing edit codepoint");
    const auto cp = scalar(a.at("codepoint"));
    if (op == "clone") {
        fields(a, {"op", "codepoint", "source"});
        check(find_letter(d, cp) == d.letters.end(), "Clone would overwrite a glyph");
        auto copy = letter(d, scalar(a.at("source")));
        std::vector<DesignAnchor> anchors;
        for (const auto &v : d.anchors)
            if (v.scalar == copy.scalar)
                anchors.push_back({cp, v.name, v.position});
        d.anchors.insert(d.anchors.end(), anchors.begin(), anchors.end());
        copy.scalar = cp;
        d.letters.push_back(std::move(copy));
        return;
    }
    auto &g = target(d, a);
    if (op == "remap") {
        fields(a, {"op", "codepoint", "newCodepoint"});
        const auto dest = scalar(a.at("newCodepoint"));
        check(find_letter(d, dest) == d.letters.end(), "Remap would overwrite a glyph");
        g.scalar = dest;
        for (auto &anchor : d.anchors)
            if (anchor.scalar == cp)
                anchor.scalar = dest;
        for (auto &pair : d.kerning) {
            if (pair.left == cp)
                pair.left = dest;
            if (pair.right == cp)
                pair.right = dest;
        }
    } else if (op == "remove") {
        fields(a, {"op", "codepoint"});
        std::erase_if(d.anchors, [&](const auto &v) { return v.scalar == cp; });
        std::erase_if(d.kerning, [&](const auto &v) { return v.left == cp || v.right == cp; });
        d.letters.erase(find_letter(d, cp));
    } else if (op == "anchor" || op == "drop_anchor") {
        if (op == "anchor")
            fields(a, {"op", "codepoint", "name", "x", "y"});
        else
            fields(a, {"op", "codepoint", "name"});
        const auto name = string(a.at("name"));
        const auto removed = std::erase_if(d.anchors, [&](const auto &v) { return v.scalar == cp && v.name == name; });
        if (op == "anchor")
            d.anchors.push_back({cp, name, point(a)});
        else
            check(removed == 1, "Missing anchor");
    } else if (op == "attach") {
        fields(a, {"op", "codepoint", "mark", "baseAnchor", "markAnchor"});
        const auto mark = scalar(a.at("mark"));
        const auto p = anchor(d, cp, string(a.at("baseAnchor")));
        const auto q = anchor(d, mark, string(a.at("markAnchor")));
        const auto copy = transformed(letter(d, mark).outline, {1, 0, 0, 1, p.x - q.x, p.y - q.y});
        g.outline.contours.insert(g.outline.contours.end(), copy.contours.begin(), copy.contours.end());
    } else if (op == "advance") {
        fields(a, {"op", "codepoint", "advance"});
        g.advance = index(a.at("advance"));
    } else if (op == "transform") {
        fields(a, {"op", "codepoint", "matrix"});
        const auto &m = array(a.at("matrix"), 6, 6);
        const auto factor = [&](unsigned i) { return Rational(number(m[i], -64, 64, 65536)); };
        const Affine map{factor(0), factor(1), factor(2), factor(3), coord(m[4]), coord(m[5])};
        check(map.xx * map.yy != map.xy * map.yx, "Singular transform");
        g.outline = transformed(g.outline, map);
        for (auto &v : d.anchors)
            if (v.scalar == cp)
                v.position = map.apply(v.position);
    } else if (op == "merge") {
        fields(a, {"op", "codepoint", "contour", "segment"});
        auto merged = unsubdivide({&g.outline, 1}, index(a.at("contour")), index(a.at("segment")), {}, stop);
        check(merged.parameter.has_value(), "No exact common subdivision at this node");
        g.outline = std::move(merged.masters.front());
    } else if (op == "mix") {
        fields(a, {"op", "codepoint", "other", "t"});
        const auto &other = letter(d, scalar(a.at("other")));
        const Rational t(number(a.at("t"), 0, 1, 65536));
        auto blended = interpolate(g.outline, other.outline, t);
        check(blended.has_value(), "Incompatible masters");
        g.outline = std::move(*blended);
        g.advance = static_cast<unsigned>(rounded((1 - t) * g.advance + t * other.advance));
    } else if (op == "direction" || op == "boolean") {
        const auto small = [](const Outline &o) {
            std::size_t n = 0;
            for (const auto &c : o.contours)
                n += c.size();
            check(n <= 96, "Operation limited to 96 segments per glyph");
        };
        small(g.outline);
        std::optional<Outline> result;
        if (op == "direction") {
            fields(a, {"op", "codepoint"});
            result = with_direction(g.outline, Direction::truetype);
        } else {
            fields(a, {"op", "codepoint", "other", "mode"});
            const auto &other = letter(d, scalar(a.at("other"))).outline;
            small(other);
            const auto mode = string(a.at("mode"));
            const std::map<std::string, BooleanOp> modes{{"union", BooleanOp::unite}, {"subtract", BooleanOp::subtract},
                {"intersect", BooleanOp::intersect}, {"xor", BooleanOp::exclusive}};
            check(modes.contains(mode), "Unknown Boolean operation");
            result = combine(g.outline, other, modes.at(mode));
        }
        check(result.has_value(), "Geometry could not be resolved");
        g.outline = std::move(*result);
    } else {
        nodes(g, op, a);
    }
}

void quantize(FontDesign &d) {
    for (auto &g : d.letters)
        snap(g.outline);
    for (auto &a : d.anchors) {
        for (auto *x : {&a.position.x, &a.position.y}) {
            check(*x >= -32768 && *x <= 32767, "Anchor overflow");
            *x = Rational(rounded(*x * 64), 64);
        }
    }
}
} // namespace

const Letter &letter(const FontDesign &d, unsigned cp) {
    auto it = find_letter(d, cp);
    if (it == d.letters.end())
        throw std::invalid_argument("No drawing for " + label(cp));
    return *it;
}

void edit(FontDesign &d, const j::array &ops, const Fonts &fonts, std::stop_token stop) {
    std::size_t costly = 0;
    for (std::size_t i = 0; i < ops.size(); ++i) {
        if (stop.stop_requested())
            throw std::runtime_error("Edit cancelled");
        try {
            const auto &op = object(ops[i]);
            auto args = op;
            const auto *snap_to_grid = op.if_contains("snap");
            if (snap_to_grid) {
                check(snap_to_grid->is_bool(), "Expected boolean snap");
                args.erase("snap");
            }
            if (auto *name = args.if_contains("op"); name && (*name == "boolean" || *name == "direction"))
                check(++costly <= 8, "At most eight fill operations per batch");
            operation(d, args, fonts, stop);
            budget(d);
            if (snap_to_grid && snap_to_grid->as_bool())
                quantize(d);
        } catch (const std::exception &e) {
            throw std::invalid_argument("Edit " + std::to_string(i) + ": " + e.what());
        }
    }
    validate_design(d, stop);
}
} // namespace glyphometry::mcp
