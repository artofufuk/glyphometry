#include "design.hpp"
#include "proof.hpp"

#include <glyphometry/glyph_math.hpp>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace glyphometry::mcp {
// Boost.JSON has validated the entire frame as UTF-8. Decode the text in
// scalar order without normalizing or silently replacing unknown mappings.
std::vector<std::uint32_t> scalars(const j::value &v) {
    check(v.is_string() && !v.as_string().empty() && v.as_string().size() <= 384, "Expected 1 to 96 characters");
    std::vector<std::uint32_t> result;
    unsigned remaining = 0, cp = 0;
    for (unsigned char c : v.as_string()) {
        if (remaining) {
            check((c & 0xc0) == 0x80, "Invalid continuation byte");
            cp = cp * 64 + (c & 63);
            --remaining;
        } else if (c < 128) {
            cp = c;
        } else {
            check(c >= 0xc2 && c <= 0xf4, "Invalid UTF-8");
            remaining = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
            cp = c & (63u >> remaining);
        }
        if (!remaining) {
            check(cp >= 32 && cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff), "Invalid design character");
            result.push_back(cp);
        }
    }
    check(!remaining && result.size() <= 96, "Expected 1 to 96 characters");
    return result;
}

namespace {
void running(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Study cancelled");
}

bool flag(const j::object &a, const char *key, bool fallback = false) {
    if (const auto *v = a.if_contains(key)) {
        check(v->is_bool(), "Expected a boolean option");
        return v->as_bool();
    }
    return fallback;
}

std::size_t segments(const Outline &o) {
    std::size_t n = 0;
    for (const auto &c : o.contours)
        n += c.size();
    return n;
}

int adjustment(const FontDesign &d, unsigned left, unsigned right) {
    for (const auto &k : d.kerning)
        if (k.left == left && k.right == right)
            return k.adjustment;
    return 0;
}

j::array intervals(const Roots &roots) {
    j::array values;
    for (const auto &v : roots.exact)
        values.push_back(j::array{v.str(), v.str()});
    for (const auto &r : roots.enclosed)
        values.push_back(j::array{r[0].str(), r[1].str()});
    return values;
}

j::object summary(const Letter &g) {
    const auto &o = g.outline;
    j::object row{{"codepoint", g.scalar}, {"advance", g.advance}, {"contours", o.contours.size()},
                  {"segments", segments(o)}, {"signedArea", signed_area(o).str()}};
    if (const auto b = bounds(o)) {
        row["box"] = j::array{b->xmin.str(), b->ymin.str(), b->xmax.str(), b->ymax.str()};
        row["boundsExact"] = b->exact;
        const Rational rsb = g.advance - b->xmax;
        row["sidebearingLower"] = j::array{b->xmin.str(), rsb.str()};
    }
    return row;
}

j::object inspect(const FontDesign &d, const j::object &a, std::stop_token stop) {
    fields(a, {"codepoint"}, {"rows", "columns"});
    const auto &g = letter(d, scalar(a.at("codepoint")));
    const auto &o = g.outline;
    check(segments(o) <= 512, "Inspection limit is 512 segments");
    auto out = summary(g);
    j::array nodes, anchors, slices;
    for (const auto &v : d.anchors)
        if (v.scalar == g.scalar)
            anchors.push_back(j::object{{"name", v.name}, {"x", v.position.x.str()}, {"y", v.position.y.str()}});
    for (std::size_t k = 0; k < o.contours.size(); ++k) {
        const auto &c = o.contours[k];
        for (const auto &n : contour_metrics(c, k)) {
            running(stop);
            const auto &s = c[n.segment];
            j::object node{{"contour", k}, {"segment", n.segment}, {"x", n.position.x.str()}, {"y", n.position.y.str()},
                {"join", name(n.join)}, {"turnDegrees", n.turn_angle_deg}, {"incomingLength", n.handle_in},
                {"outgoingLength", n.handle_out}, {"degree", s.size() - 1}};
            if (s.size() > 2)
                node["extrema"] = intervals(extrema(s));
            if (s.size() == 4) {
                node["inflections"] = intervals(inflections(s));
                node["selfIntersection"] = name(self_intersection(s).kind);
            }
            nodes.push_back(std::move(node));
        }
    }
    for (const auto *key : {"rows", "columns"}) {
        if (const auto *values = a.if_contains(key)) {
            for (const auto &v : array(*values, 1, 16)) {
                running(stop);
                const Rational t(number(v, -32768, 32767, 64));
                j::array ink;
                if (std::string_view(key) == "rows") {
                    for (const auto &s : horizontal_spans(o, t))
                        ink.push_back(j::array{s.x0, s.x1, s.x1 - s.x0});
                } else {
                    for (const auto &s : vertical_spans(o, t))
                        ink.push_back(j::array{s.y0, s.y1, s.y1 - s.y0});
                }
                slices.push_back(j::object{{"axis", key}, {"at", v}, {"ink", std::move(ink)}});
            }
        }
    }
    out["anchors"] = std::move(anchors);
    out["nodes"] = std::move(nodes);
    out["approximateSlices"] = std::move(slices);
    return out;
}

j::object audit(const FontDesign &d, const j::object &a, std::stop_token stop) {
    fields(a, {}, {"text"});
    j::array missing, rows;
    if (a.if_contains("text")) {
        std::set<unsigned> seen;
        for (unsigned cp : scalars(a.at("text")))
            if (seen.insert(cp).second && std::none_of(d.letters.begin(), d.letters.end(),
                    [&](const auto &g) { return g.scalar == cp; }))
                missing.emplace_back(cp);
    }
    unsigned flagged = 0;
    for (const auto &g : d.letters) {
        running(stop);
        auto row = summary(g);
        j::array issues;
        const auto &o = g.outline;
        if (o.contours.empty() && g.scalar != 32 && g.scalar != 160)
            issues.emplace_back("blank");
        if (const auto b = bounds(o)) {
            if (b->ymin < d.options.descent || b->ymax > d.options.ascent)
                issues.emplace_back("check_vertical_extents");
            if (b->xmin < 0 || b->xmax > g.advance)
                issues.emplace_back("overhang");
        }
        for (const auto &c : o.contours) {
            if (!signed_area(c))
                issues.emplace_back("zero_signed_area");
            const auto kinds = joins(c);
            if (std::find(kinds.begin(), kinds.end(), Join::cusp) != kinds.end())
                issues.emplace_back("cusp");
        }
        if (!o.contours.empty() && segments(o) <= 96) {
            const auto fill = fill_moments(o, 8);
            if (fill.stop == FillStop::complete) {
                row["fillArea"] = fill.moments.area.str();
                if (std::any_of(fill.face_winding.begin(), fill.face_winding.end(), [](auto w) { return w != 0 && w != -1; }))
                    issues.emplace_back("check_winding");
            } else {
                issues.emplace_back("topology_unresolved");
            }
        } else if (!o.contours.empty()) {
            issues.emplace_back("topology_budget");
        }
        if (!issues.empty())
            ++flagged;
        row["review"] = std::move(issues);
        rows.push_back(std::move(row));
    }
    return {{"glyphs", std::move(rows)}, {"flagged", flagged}, {"missing", std::move(missing)}};
}

struct Profile {
    double optical{};
    unsigned samples{};
};

// Soft minimum of facing-edge gaps. Subtracting the smallest value keeps
// the exponent bounded and makes the score translation-equivariant.
Profile profile(const Letter &l, const Letter &r, std::stop_token stop) {
    check(segments(l.outline) <= 256 && segments(r.outline) <= 256, "Pair limit is 256 segments per glyph");
    const auto a = bounds(l.outline), b = bounds(r.outline);
    if (!a || !b)
        return {};
    const auto lo = std::max(a->ymin, b->ymin), hi = std::min(a->ymax, b->ymax);
    if (lo >= hi)
        return {};
    std::vector<double> gaps;
    for (unsigned i = 0; i < 24; ++i) {
        running(stop);
        const Rational y = lo + (hi - lo) * (2 * i + 1) / 48;
        const auto left = horizontal_spans(l.outline, y, Rational(1, 256));
        const auto right = horizontal_spans(r.outline, y, Rational(1, 256));
        if (!left.empty() && !right.empty())
            gaps.push_back(l.advance + right.front().x0 - left.back().x1);
    }
    if (gaps.empty())
        return {};
    const double smallest = *std::min_element(gaps.begin(), gaps.end());
    const double scale = l.outline.units_per_em / 18.0;
    double total = 0;
    for (double gap : gaps)
        total += std::exp((smallest - gap) / scale);
    return {smallest - scale * std::log(total / gaps.size()), static_cast<unsigned>(gaps.size())};
}

int ceiling(const Rational &value) {
    const auto n = numerator(value), d = denominator(value);
    return (n / d).convert_to<int>() + (n > 0 && n % d != 0);
}

j::object spacing(const FontDesign &d, const j::object &a, std::stop_token stop) {
    fields(a, {"text", "minimum"}, {"target", "reference", "grid"});
    const auto text = scalars(a.at("text"));
    check(text.size() > 1, "Expected a pair or word");
    const auto *reference = a.if_contains("reference"), *desired = a.if_contains("target");
    check((reference != nullptr) != (desired != nullptr), "Choose a target gap or a reference pair");
    const Rational minimum(number(a.at("minimum"), 0, 16384, 64));
    double target = 0;
    if (reference) {
        const auto pair = scalars(*reference);
        check(pair.size() == 2, "Expected two reference characters");
        const auto p = profile(letter(d, pair[0]), letter(d, pair[1]), stop);
        check(p.samples > 0, "Reference has no common ink rows");
        target = p.optical + adjustment(d, pair[0], pair[1]);
    } else {
        target = number(*desired, 0, 16384, 64);
    }
    std::optional<Font> encoded;
    if (flag(a, "grid", true))
        encoded.emplace(compile_design(d, stop).bytes);
    j::array rows, suggestions;
    std::set<std::pair<unsigned, unsigned>> seen;
    for (std::size_t i = 1; i < text.size(); ++i) {
        const auto l = text[i - 1], r = text[i];
        if (!seen.emplace(l, r).second)
            continue;
        check(seen.size() <= 32, "At most 32 distinct pairs per study");
        const auto &left = letter(d, l), &right = letter(d, r);
        const int current = adjustment(d, l, r);
        const auto p = profile(left, right, stop);
        j::object row{{"left", l}, {"right", r}, {"current", current}, {"samples", p.samples}};
        const auto envelope = [&](const Outline &x, const Outline &y) -> std::optional<HorizontalDistance> {
            running(stop);
            if (segments(x) > 512 || segments(y) > 512)
                return {};
            auto result = horizontal_distance(x, y, Rational(1, 64));
            if (result) {
                result->lower += left.advance;
                result->upper += left.advance;
            }
            return result;
        };
        const auto src = p.samples ? envelope(left.outline, right.outline) : std::nullopt;
        auto grid = src;
        if (encoded && src)
            grid = envelope(encoded->outline(encoded->glyph_id(l).value()), encoded->outline(encoded->glyph_id(r).value()));
        if (!src || !grid) {
            row["status"] = "unresolved";
        } else {
            const Rational bound = std::min(src->lower, grid->lower);
            const int floor = ceiling(minimum - bound);
            const int ideal = static_cast<int>(std::round(target - p.optical));
            const int chosen = std::max({ideal, floor, -32768});
            row["unadjustedSourceGap"] = j::array{src->lower.str(), src->upper.str()};
            if (encoded)
                row["unadjustedGridGap"] = j::array{grid->lower.str(), grid->upper.str()};
            row["opticalBefore"] = p.optical + current;
            if (chosen > 32767) {
                row["status"] = "out_of_range";
            } else {
                const Rational guaranteed = bound + chosen;
                row["status"] = chosen == ideal ? "fitted" : "limited";
                row["suggested"] = chosen;
                row["opticalAfter"] = p.optical + chosen;
                row["horizontalLowerAfter"] = guaranteed.str();
                if (chosen != current)
                    suggestions.push_back(j::object{{"op", "kern"}, {"left", l}, {"right", r}, {"adjustment", chosen}});
            }
        }
        rows.push_back(std::move(row));
    }
    return {{"target", target}, {"minimum", minimum.str()}, {"gridChecked", encoded.has_value()},
            {"pairs", std::move(rows)}, {"edits", std::move(suggestions)}};
}

Report sheet(const FontDesign &d, const j::object &a, std::stop_token stop) {
    fields(a, {"text"}, {"ppem", "guides", "grid"});
    const auto codepoints = scalars(a.at("text"));
    const auto ppem = a.if_contains("ppem") ? index(a.at("ppem"), 192) : 96;
    const bool grid = flag(a, "grid");
    FontDesign decoded;
    if (grid) {
        const Font font(compile_design(d, stop).bytes);
        decoded = d;
        for (auto &g : decoded.letters)
            g.outline = font.outline(font.glyph_id(g.scalar).value());
    }
    auto image = proof(grid ? decoded : d, codepoints, ppem, flag(a, "guides"), stop);
    j::array slots;
    for (const auto &slot : image.slots)
        slots.push_back(j::object{{"codepoint", slot.scalar}, {"origin", slot.x}, {"advance", slot.advance},
                                  {"adjustment", slot.kerning}});
    Report r;
    r.fields = {{"slots", std::move(slots)}, {"advance", image.advance}, {"grid", grid}, {"nominal", true}};
    r.png = std::move(image.png);
    r.svg = std::move(image.svg);
    return r;
}
} // namespace

Report study(const FontDesign &d, std::string_view name, const j::object &a, std::stop_token stop) {
    if (name == "proof_text")
        return sheet(d, a, stop);
    if (name == "audit_design")
        return {audit(d, a, stop), {}, {}};
    if (name == "inspect_glyph")
        return {inspect(d, a, stop), {}, {}};
    if (name == "space_text")
        return {spacing(d, a, stop), {}, {}};
    if (name == "check_masters") {
        fields(a, {"first", "second"});
        const auto &first = letter(d, scalar(a.at("first"))).outline;
        const auto &second = letter(d, scalar(a.at("second"))).outline;
        check(segments(first) <= 256 && segments(second) <= 256, "Maximum 256 segments per master");
        const auto problems = interpolation_hazards(first, second);
        j::array events;
        if (problems)
            for (const auto &p : *problems)
                events.push_back(j::object{{"contour", p.contour}, {"segment", p.segment},
                    {"kind", glyphometry::name(p.kind)}, {"at", intervals(p.at)}});
        return {{{"compatible", problems.has_value()}, {"hazards", std::move(events)}}, {}, {}};
    }
    throw std::invalid_argument("Unknown design tool");
}
} // namespace glyphometry::mcp
