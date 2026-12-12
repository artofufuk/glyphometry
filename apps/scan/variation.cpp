#include "variation.hpp"
#include "report.hpp"
#include <glyphometry/deviation.hpp>
#include <glyphometry/support.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace glyphometry::cli {
namespace {

constexpr auto help = R"(glyphometry axes FONT [--json]
glyphometry instance FONT GLYPH [--at TAG=VALUE] [--json]
glyphometry deviation FONT GLYPH|--all --axis TAG=MIN:MAX [--at TAG=VALUE]
                      [--threshold UNITS] [--json] [--ci]
glyphometry fit FONT GLYPH... --target MIN:MAX --axis TAG=MIN:MAX [--at TAG=VALUE] [--json]
glyphometry plan FONT GLYPH|--all --axis TAG=MIN:MAX [--at TAG=VALUE]
                 [--threshold UNITS] [--json]

Select a glyph by U+ value, decimal ID or stored name. Repeat --at for
fixed coordinates and --axis for varying axes. Values use user units.
Unspecified axes use their defaults. Use decimals or exact fractions.
A leading ~ marks a rounded display value. JSON preserves exact fractions.
Plan finds a smallest subset of knots on one axis that keeps the
corresponding outline error within the threshold across the selection.
Fit returns all positions in one axis range whose summed horizontal
advances are within the target in font units. Glyphs stay fixed.
No shaping, kerning or positioning adjustments are applied.
Instance JSON is an outline accepted by the --paths commands.

Deviation measures corresponding curve points against the outer corner
blend in normalized, post-avar coordinates. --all emits one JSON line per
glyph and a final summary with --json. --ci returns 1 if any distance
exceeds the threshold (default 0). Invalid or incomplete queries return 2.
)";

using Coordinates = std::map<std::string, Rational>;

struct Options {
    Coordinates fixed;
    std::map<std::string, MeasureInterval> intervals;
    Rational threshold{};
    std::optional<MeasureInterval> target;
    bool machine{}, ci{};
};

MeasureInterval read_interval(std::string_view value) {
    const auto colon = value.find(':');
    if (colon == value.npos)
        throw std::invalid_argument("Expected a minimum and maximum separated by a colon");
    return {parse_rational(value.substr(0, colon)), parse_rational(value.substr(colon + 1))};
}

Options parse(std::span<const std::string> args, bool deviation, bool fit = false) {
    Options options;
    bool threshold = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto &token = args[i];
        if (token == "--json" && !options.machine) {
            options.machine = true;
        } else if (token == "--target" && fit && !options.target && i + 1 < args.size()) {
            options.target = read_interval(args[++i]);
        } else if (token == "--ci" && deviation && !fit && !options.ci) {
            options.ci = true;
        } else if (token == "--threshold" && deviation && !fit && !threshold && i + 1 < args.size()) {
            options.threshold = parse_rational(args[++i]);
            if (options.threshold < 0)
                throw std::invalid_argument("Expected a nonnegative distance threshold");
            threshold = true;
        } else if ((token == "--at" || (token == "--axis" && deviation)) && i + 1 < args.size()) {
            const std::string_view item = args[++i];
            if (item.size() < 6 || item[4] != '=')
                throw std::invalid_argument("Expected TAG=VALUE or TAG=MIN:MAX");
            const std::string tag(item.substr(0, 4));
            if (options.fixed.contains(tag) || options.intervals.contains(tag))
                throw std::invalid_argument("Repeated axis " + tag);
            const auto value = item.substr(5);
            if (token == "--at") {
                options.fixed.emplace(tag, parse_rational(value));
            } else {
                options.intervals.emplace(tag, read_interval(value));
            }
        } else {
            throw std::invalid_argument("Unknown, repeated or incomplete option " + token);
        }
    }
    if (deviation && options.intervals.empty())
        throw std::invalid_argument("Specify at least one --axis TAG=MIN:MAX");
    return options;
}

GlyphId select(const Font &font, const std::string &selector) {
    if (selector.empty() || selector.find_first_not_of("0123456789") != std::string::npos)
        return select_glyph(font, selector);
    unsigned id{};
    const auto result = std::from_chars(selector.data(), selector.data() + selector.size(), id);
    if (result.ec != std::errc{} || id >= font.glyph_count())
        throw std::invalid_argument("Glyph ID outside the font inventory");
    return static_cast<GlyphId>(id);
}

json::array interval(const MeasureInterval &range) { return {range.lower.str(), range.upper.str()}; }

std::string display(const Rational &value) {
    if (denominator(value) == 1)
        return value.str();
    const double d = value.convert_to<double>();
    if (!std::isfinite(d) || d == 0)
        return value.str();
    std::ostringstream text;
    text << '~' << std::setprecision(10) << d;
    return text.str();
}

std::string display_range(const MeasureInterval &range) {
    if (range.lower == range.upper)
        return display(range.lower);
    return "[" + display(range.lower) + ", " + display(range.upper) + "]";
}

json::object query(const Options &options) {
    json::object fixed, ranges;
    for (const auto &[tag, value] : options.fixed)
        fixed[tag] = value.str();
    for (const auto &[tag, range] : options.intervals)
        ranges[tag] = interval(range);
    return {{"at", std::move(fixed)}, {"ranges", std::move(ranges)}};
}

json::object coordinates(const AxisSpace &space, std::span<const Rational> location) {
    json::object result;
    for (std::size_t i = 0; i < location.size(); ++i)
        result[space.axes()[i].tag] = location[i].str();
    return result;
}

void print_axes(const VariableFont &font, bool machine) {
    json::array axes;
    for (const auto &a : font.space().axes()) {
        if (!machine) {
            std::cout << a.tag << "  min " << a.minimum << "  default " << a.default_value << "  max " << a.maximum
                      << (a.hidden ? "  hidden" : "") << '\n';
            continue;
        }
        json::array knots;
        for (const auto &k : a.avar)
            knots.push_back(json::array{k.from.str(), k.to.str()});
        axes.push_back(json::object{{"tag", a.tag}, {"minimum", a.minimum.str()}, {"default", a.default_value.str()},
                                    {"maximum", a.maximum.str()}, {"hidden", a.hidden}, {"name_id", a.name_id},
                                    {"avar", std::move(knots)}});
    }
    if (!machine)
        return;
    json::array names;
    for (const auto &instance : font.space().instances())
        names.push_back(json::object{{"name_id", instance.name_id}, {"implicit", instance.implicit},
                                     {"coordinates", coordinates(font.space(), instance.coordinates)}});
    std::cout << json::serialize(json::object{{"schema", "glyphometry.axes/1"}, {"sha256", font.font().sha256()},
                                              {"units_per_em", font.font().units_per_em()},
                                              {"axes", std::move(axes)}, {"instances", std::move(names)}}) << '\n';
}

void instance(const VariableFont &font, GlyphId id, const Options &options) {
    const auto location = font.space().normalize_tags(options.fixed);
    const auto drawing = font.glyph(id).at(location);
    const auto width = font.advance_at(id, location);
    if (!options.machine) {
        std::cout << "gid " << id << "  contours " << drawing.contours.size() << "  advance " << width << '\n';
        for (std::size_t i = 0; i < location.size(); ++i)
            std::cout << font.space().axes()[i].tag << "  normalized " << location[i] << '\n';
        return;
    }
    json::array contours;
    for (const auto &path : drawing.contours) {
        json::array segments;
        for (const auto &curve : path) {
            json::array points;
            for (const auto &p : curve)
                points.push_back(json::array{p.x.str(), p.y.str()});
            segments.push_back(std::move(points));
        }
        contours.push_back(std::move(segments));
    }
    const json::object output{{"schema", 1}, {"sha256", font.font().sha256()}, {"gid", id},
                              {"units_per_em", drawing.units_per_em}, {"frame_id", drawing.frame},
                              {"query", query(options)}, {"normalized", coordinates(font.space(), location)},
                              {"advance", width.str()},
                              {"contours", std::move(contours)}};
    std::cout << json::serialize(output) << '\n';
}

DeviationOptions slice(const AxisSpace &space, const Options &options) {
    DeviationOptions result;
    result.fixed = space.normalize_tags(options.fixed);
    result.threshold = options.threshold;
    const auto &axes = space.axes();
    for (const auto &[tag, range] : options.intervals) {
        const auto it = std::find_if(axes.begin(), axes.end(), [&](const auto &a) { return a.tag == tag; });
        if (it == axes.end() || range.lower < it->minimum || range.upper > it->maximum || range.lower >= range.upper)
            throw std::invalid_argument("Unknown axis or invalid user range for " + tag);
        const auto i = static_cast<std::size_t>(it - axes.begin());
        const Rational low = space.normalize_tags({{tag, range.lower}})[i];
        const Rational high = space.normalize_tags({{tag, range.upper}})[i];
        if (low == high)
            throw std::invalid_argument("Both ends map to the same normalized coordinate for " + tag);
        result.ranges.push_back({i, low, high});
    }
    return result;
}

const char *relation(DeviationRelation value) {
    switch (value) {
    case DeviationRelation::below: return "below";
    case DeviationRelation::equal: return "equal";
    case DeviationRelation::above: return "above";
    }
    throw std::logic_error("Unknown deviation relation");
}

MeasureInterval distance_bounds(const MeasureInterval &squared) {
    return {SupportValue{0, squared.lower}.bounds(24).lower, SupportValue{0, squared.upper}.bounds(24).upper};
}

void print_deviation(const VariableFont &font, GlyphId id, const Options &options, const InterpolationDeviation &r) {
    const auto &space = font.space();
    const auto peak = distance_bounds(r.peak_squared);
    const auto user_position = [&](std::size_t i, const MeasureInterval &range) {
        const auto inverse = space.preimage(i, r.location->normalized[i]);
        return MeasureInterval{std::max(inverse.lower, range.lower), std::min(inverse.upper, range.upper)};
    };
    if (!options.machine) {
        std::cout << "gid " << id << "  peak " << display_range(peak) << "  "
                  << relation(r.relation) << ' ' << options.threshold << "  cells " << r.cells;
        if (r.location) {
            std::cout << "  contour " << r.location->contour << "  segment " << r.location->segment
                      << "  t " << display_range(r.location->parameter);
            for (std::size_t i = 0; i < space.axes().size(); ++i) {
                const auto &tag = space.axes()[i].tag;
                const auto range = options.intervals.find(tag);
                if (range != options.intervals.end())
                    std::cout << "  " << tag << ' ' << display_range(user_position(i, range->second));
            }
        }
        std::cout << '\n';
        return;
    }
    json::object report{{"schema", "glyphometry.deviation/1"}, {"sha256", font.font().sha256()},
                        {"gid", id}, {"cells", r.cells}, {"vertices", r.vertices}, {"units_per_em", font.font().units_per_em()},
                        {"query", query(options)}, {"threshold", options.threshold.str()}, {"relation", relation(r.relation)},
                        {"peak", interval(peak)}, {"peak_squared", interval(r.peak_squared)},
                        {"control_squared", r.control_squared.str()}, {"location", nullptr}};
    if (r.location) {
        const auto &w = *r.location;
        json::object user;
        for (std::size_t i = 0; i < space.axes().size(); ++i) {
            const auto &tag = space.axes()[i].tag;
            const auto range = options.intervals.find(tag);
            if (range == options.intervals.end())
                continue;
            user[tag] = interval(user_position(i, range->second));
        }
        report["location"] = json::object{{"normalized", coordinates(space, w.normalized)}, {"user", std::move(user)},
                                          {"contour", w.contour}, {"segment", w.segment}, {"t", interval(w.parameter)}};
    }
    std::cout << json::serialize(report) << '\n';
}

void plan(const VariableFont &font, const std::string &selector, const Options &options) {
    if (options.intervals.size() != 1 || options.ci)
        throw std::invalid_argument("Plan requires one --axis and does not accept --ci");
    std::vector<GlyphId> selection;
    if (selector != "--all")
        selection.push_back(select(font.font(), selector));
    const auto model = slice(font.space(), options);
    const auto result = plan_axis(font, model, selection);
    if (!result.plan)
        throw Unsupported("Axis planning stopped at a resource limit");
    const auto &answer = *result.plan;
    const auto peak = distance_bounds(answer.peak_squared);
    const auto &[tag, range] = *options.intervals.begin();
    json::array chosen;
    for (const auto &x : answer.retained) {
        auto user = font.space().preimage(model.ranges.front().axis, x);
        user.lower = std::max(user.lower, range.lower);
        user.upper = std::min(user.upper, range.upper);
        if (options.machine)
            chosen.push_back(json::object{{"normalized", x.str()}, {"user", interval(user)}});
        else
            std::cout << tag << " " << display_range(user) << "  normalized " << x << '\n';
    }
    if (!options.machine) {
        std::cout << answer.glyphs << (answer.glyphs == 1 ? " glyph  " : " glyphs  ")
                  << answer.retained.size() << " of " << answer.candidates.size()
                  << " knots retained  peak " << display_range(peak) << "  threshold " << model.threshold << '\n';
        return;
    }
    json::array candidates, costs, rejected;
    for (const auto &knot : answer.candidates)
        candidates.push_back(json::value(knot.str()));
    for (const auto cost : answer.minimum_intervals)
        costs.push_back(cost);
    for (const auto &edge : answer.rejected)
        rejected.push_back(json::object{{"first", edge.first}, {"last", edge.last}, {"gid", edge.glyph}});
    const json::object report{{"schema", "glyphometry.plan/1"}, {"sha256", font.font().sha256()},
                              {"query", query(options)}, {"gid", selection.empty() ? json::value(nullptr) : json::value(selection.front())},
                              {"axis", tag}, {"glyphs", answer.glyphs}, {"threshold", model.threshold.str()},
                              {"units_per_em", font.font().units_per_em()}, {"peak", interval(peak)},
                              {"peak_squared", interval(answer.peak_squared)},
                              {"candidates", std::move(candidates)}, {"minimum_intervals", std::move(costs)},
                              {"retained", std::move(chosen)}, {"rejected", std::move(rejected)}};
    std::cout << json::serialize(report) << '\n';
}

void fit(const VariableFont &font, std::span<const std::string> args) {
    std::vector<GlyphId> run;
    while (!args.empty() && !args.front().starts_with("--")) {
        run.push_back(select(font.font(), args.front()));
        args = args.subspan(1);
    }
    const auto options = parse(args, true, true);
    if (run.empty() || !options.target || options.intervals.size() != 1)
        throw std::invalid_argument("Fit requires glyphs, one --axis and a --target MIN:MAX");
    const auto &[tag, range] = *options.intervals.begin();
    const auto result = font.fit_advances(run, {tag, range, *options.target, options.fixed});
    if (!result.fit)
        throw Unsupported("Advance fitting stopped at a resource limit");
    const auto &answer = *result.fit;
    if (!options.machine) {
        std::cout << "unpositioned advance " << display_range(answer.extent)
                  << "  " << answer.solutions.size()
                  << (answer.solutions.size() == 1 ? " matching interval\n" : " matching intervals\n");
        for (const auto &x : answer.solutions)
            std::cout << tag << " " << display_range(x) << "\n";
        return;
    }
    json::array glyphs, profile, solutions;
    for (auto id : run)
        glyphs.push_back(id);
    for (const auto &knot : answer.profile)
        profile.push_back(json::object{{"normalized", knot.normalized.str()}, {"advance", knot.advance.str()}});
    for (const auto &x : answer.solutions)
        solutions.push_back(interval(x));
    const json::object report{{"schema", "glyphometry.fit/1"}, {"sha256", font.font().sha256()},
                              {"units_per_em", font.font().units_per_em()}, {"query", query(options)},
                              {"glyphs", std::move(glyphs)}, {"target", interval(*options.target)},
                              {"extent", interval(answer.extent)}, {"profile", std::move(profile)},
                              {"solutions", std::move(solutions)}};
    std::cout << json::serialize(report) << '\n';
}

int deviations(const VariableFont &font, const std::string &selector, const Options &options) {
    const auto model = slice(font.space(), options);
    const bool all = selector == "--all";
    const std::size_t first = all ? 0 : select(font.font(), selector);
    const std::size_t end = all ? font.font().glyph_count() : first + 1;
    std::size_t above = 0;
    for (auto i = first; i < end; ++i) {
        const auto id = static_cast<GlyphId>(i);
        const auto result = interpolation_deviation(font.glyph(id), model);
        if (!result.report)
            throw Unsupported("Incomplete deviation query at glyph " + std::to_string(id));
        const bool failed = result.report->relation == DeviationRelation::above;
        above += failed;
        if (!all || options.machine || failed)
            print_deviation(font, id, options, *result.report);
        if (!std::cout)
            throw std::runtime_error("Cannot write deviation report");
    }
    if (all) {
        if (options.machine)
            std::cout << json::serialize(json::object{{"schema", "glyphometry.deviation-summary/1"},
                                                      {"sha256", font.font().sha256()}, {"query", query(options)},
                                                      {"threshold", options.threshold.str()},
                                                      {"glyphs", end}, {"above", above}}) << '\n';
        else
            std::cout << end << " glyphs  " << above << " above threshold\n";
    }
    return options.ci && above ? 1 : 0;
}

} // namespace

int variation(std::span<const std::string> args) {
    if (args.size() == 2 && (args[1] == "--help" || args[1] == "-h")) {
        std::cout << help;
        return 0;
    }
    if (args.size() < 2)
        throw std::invalid_argument("Expected a variable font path");
    const VariableFont font(args[1]);
    int status = 0;
    if (args[0] == "axes") {
        if (args.size() > 3 || (args.size() == 3 && args[2] != "--json"))
            throw std::invalid_argument("Expected axes FONT [--json]");
        print_axes(font, args.size() == 3);
    } else if (args[0] == "fit") {
        fit(font, args.subspan(2));
    } else {
        if (args.size() < 3)
            throw std::invalid_argument("Expected a glyph selector");
        const bool query = args[0] != "instance";
        const auto options = parse(args.subspan(3), query);
        if (args[0] == "plan")
            plan(font, args[2], options);
        else if (query)
            status = deviations(font, args[2], options);
        else
            instance(font, select(font.font(), args[2]), options);
    }
    std::cout.flush();
    if (!std::cout)
        throw std::runtime_error("Cannot write variation report");
    return status;
}

} // namespace glyphometry::cli
