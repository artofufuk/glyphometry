#include "variation.hpp"
#include "atlas.hpp"
#include "report.hpp"
#include <glyphometry/deviation.hpp>
#include <glyphometry/grid_bounds.hpp>
#include <glyphometry/support.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace glyphometry::cli {
namespace {

constexpr auto help = R"(glyphometry axes FONT [--json]
glyphometry instance FONT GLYPH [--at TAG=VALUE] [--sampled 26.6|binary32] [--ppem-scale N] [--json]
glyphometry deviation FONT GLYPH|--all --axis TAG=MIN:MAX [--at TAG=VALUE]
                      [--lattice | --sampled 26.6|binary32 [--normalized-knot TAG=VALUE]]
                      [--ppem-scale N]
                      [--threshold UNITS] [--json] [--ci]
glyphometry clip FONT GLYPH|--all --axis TAG=MIN:MAX (--box XMIN YMIN XMAX YMAX | --endpoints)
                 [--at TAG=VALUE] [--ppem-scale N] [--json] [--ci]
glyphometry atlas FONT GLYPH...|--all --axis TAG=MIN:MAX [--at TAG=VALUE]
                  [--box XMIN YMIN XMAX YMAX] [--padding UNITS] [--span WIDTH]
                  [--ppem-scale N] [--max-work N] [--json] [--ci]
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
With --sampled, deviation checks only the glyph's active knots, endpoints
and any extra --normalized-knot values in post-avar coordinates. This
mode bounds the curves at those positions only. Instance advances stay exact.
With --lattice, deviation checks every post-avar F2DOT14 tick on one
axis at 26.6 precision. Endpoints and fixed values must map exactly to ticks.
For 26.6 only, --ppem-scale selects an integer multiple of units per em.
Clip checks every tick on the same grid. Give a closed box in font units
on the selected 26.6 scale. Runs use inclusive post-avar ticks. With --ci,
any crossing returns 1. Touching a boundary is allowed. --endpoints uses
the smallest box enclosing both extremes of the requested axis range.
Atlas finds the widest run of 16.16 settings that fits all selected slots.
The default uses each glyph's endpoint box. --box supplies one shared box.
--padding allows extra space on each side in font units (default 0).
--span requests the least padding for a range of that width in user units
(default the full axis interval). --ci returns 1 if that padding exceeds
the allowance. Axis settings and widths must lie on the 16.16 grid.
--max-work sets the atlas work budget (500000000 by default, 16000000000
for --all, capped at the platform size limit).
)";

using Coordinates = std::map<std::string, Rational>;

struct Options {
    Coordinates fixed;
    std::map<std::string, MeasureInterval> intervals;
    Rational threshold{};
    std::optional<MeasureInterval> target;
    std::optional<std::array<Rational, 4>> box;
    std::optional<Rational> padding, span;
    std::optional<std::size_t> max_work;
    OutlineSampling sampling{OutlinePrecision::exact};
    std::map<std::string, std::vector<Rational>> knots;
    bool machine{}, ci{}, lattice{};
};

const char *precision_name(OutlinePrecision precision) {
    switch (precision) {
    case OutlinePrecision::fixed_26_6: return "26.6";
    case OutlinePrecision::binary32: return "binary32";
    case OutlinePrecision::exact: return "exact";
    }
    throw std::logic_error("Unknown outline precision");
}

std::string sampling_label(OutlineSampling sampling) {
    std::string label = precision_name(sampling.precision);
    if (sampling.precision == OutlinePrecision::fixed_26_6)
        label += " at " + std::to_string(sampling.ppem_scale) + "x UPEM";
    return label;
}

MeasureInterval read_interval(std::string_view value) {
    const auto colon = value.find(':');
    if (colon == value.npos)
        throw std::invalid_argument("Expected a minimum and maximum separated by a colon");
    return {parse_rational(value.substr(0, colon)), parse_rational(value.substr(colon + 1))};
}

Options parse(std::span<const std::string> args, std::string_view command) {
    const bool fit = command == "fit", clip = command == "clip", atlas = command == "atlas";
    const bool deviation = command == "deviation" || command == "plan";
    Options options;
    if (clip || atlas) {
        options.lattice = true;
        options.sampling.precision = OutlinePrecision::fixed_26_6;
    }
    bool threshold = false, scale = false, endpoints = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto &token = args[i];
        if (token == "--json" && !options.machine) {
            options.machine = true;
        } else if (token == "--endpoints" && clip && !options.box && !endpoints) {
            endpoints = true;
        } else if (token == "--box" && (clip || atlas) && !options.box && !endpoints && args.size() - i > 4) {
            for (auto &value : options.box.emplace())
                value = parse_rational(args[++i]);
        } else if (token == "--padding" && atlas && !options.padding && i + 1 < args.size()) {
            options.padding = parse_rational(args[++i]);
        } else if (token == "--span" && atlas && !options.span && i + 1 < args.size()) {
            options.span = parse_rational(args[++i]);
        } else if (token == "--max-work" && atlas && !options.max_work && i + 1 < args.size()) {
            const auto &value = args[++i];
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, options.max_work.emplace());
            if (parsed.ec != std::errc{} || parsed.ptr != end || !*options.max_work)
                throw std::invalid_argument("Expected a positive atlas work budget");
        } else if (token == "--lattice" && deviation && options.sampling.precision == OutlinePrecision::exact) {
            options.lattice = true;
            options.sampling.precision = OutlinePrecision::fixed_26_6;
        } else if (token == "--sampled" && !fit && options.sampling.precision == OutlinePrecision::exact &&
                   i + 1 < args.size()) {
            const auto &value = args[++i];
            if (value == "26.6")
                options.sampling.precision = OutlinePrecision::fixed_26_6;
            else if (value == "binary32")
                options.sampling.precision = OutlinePrecision::binary32;
            else
                throw std::invalid_argument("Expected --sampled 26.6 or binary32");
        } else if (token == "--ppem-scale" && !scale && !fit && i + 1 < args.size()) {
            scale = true;
            const auto &value = args[++i];
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, options.sampling.ppem_scale);
            if (parsed.ec != std::errc{} || parsed.ptr != end || !options.sampling.ppem_scale)
                throw std::invalid_argument("Expected a positive integer ppem scale");
        } else if (token == "--normalized-knot" && deviation && i + 1 < args.size()) {
            const std::string_view item = args[++i];
            if (item.size() < 6 || item[4] != '=')
                throw std::invalid_argument("Expected --normalized-knot TAG=VALUE");
            options.knots[std::string(item.substr(0, 4))].push_back(parse_rational(item.substr(5)));
        } else if (token == "--target" && fit && !options.target && i + 1 < args.size()) {
            options.target = read_interval(args[++i]);
        } else if (token == "--ci" && (deviation || clip || atlas) && !options.ci) {
            options.ci = true;
        } else if (token == "--threshold" && deviation && !threshold && i + 1 < args.size()) {
            options.threshold = parse_rational(args[++i]);
            if (options.threshold < 0)
                throw std::invalid_argument("Expected a nonnegative distance threshold");
            threshold = true;
        } else if ((token == "--at" || (token == "--axis" && command != "instance")) && i + 1 < args.size()) {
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
    if (clip && !options.box && !endpoints)
        throw std::invalid_argument("Expected --box XMIN YMIN XMAX YMAX or --endpoints");
    if (command != "instance" && options.intervals.empty())
        throw std::invalid_argument("Specify at least one --axis TAG=MIN:MAX");
    if (options.lattice && (options.intervals.size() != 1 || !options.knots.empty()))
        throw std::invalid_argument("Grid queries require one --axis and no extra knots");
    if (!options.knots.empty() && options.sampling.precision == OutlinePrecision::exact)
        throw std::invalid_argument("--normalized-knot requires --sampled");
    if (scale && options.sampling.precision != OutlinePrecision::fixed_26_6)
        throw std::invalid_argument("--ppem-scale requires --sampled 26.6 or --lattice");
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
    json::object result{{"at", std::move(fixed)}, {"ranges", std::move(ranges)}};
    if (options.box) {
        const auto &b = *options.box;
        result["box"] = json::array{b[0].str(), b[1].str(), b[2].str(), b[3].str()};
    }
    if (options.sampling.precision != OutlinePrecision::exact) {
        result["outline_precision"] = precision_name(options.sampling.precision);
        if (options.sampling.precision == OutlinePrecision::fixed_26_6)
            result["ppem_scale"] = options.sampling.ppem_scale;
        if (options.lattice) {
            result["ticks_per_unit"] = 16384;
            return result;
        }
        json::object knots;
        for (const auto &[tag, values] : options.knots) {
            json::array list;
            for (const auto &x : values)
                list.push_back(json::value(x.str()));
            knots[tag] = std::move(list);
        }
        result["additional_normalized_knots"] = std::move(knots);
    }
    return result;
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
    const auto drawing = font.glyph(id).sample(location, options.sampling);
    const auto width = font.advance_at(id, location);
    if (!options.machine) {
        std::cout << "gid " << id << "  contours " << drawing.contours.size() << "  advance " << width << '\n';
        if (options.sampling.precision != OutlinePrecision::exact)
            std::cout << "outline precision " << sampling_label(options.sampling) << '\n';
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
    if (!options.intervals.empty() && !space.independent())
        throw Unsupported("User ranges need axes without cross-axis avar adjustments");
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

LatticeOptions lattice_slice(const DeviationOptions &model) {
    const auto tick = [](const Rational &x) {
        const Rational scaled = 16384 * x;
        if (denominator(scaled) != 1)
            throw std::invalid_argument("Expected endpoints and fixed values on the post-avar F2DOT14 grid");
        return scaled.convert_to<std::int16_t>();
    };
    const auto &range = model.ranges.at(0);
    LatticeOptions result;
    result.axis = range.axis;
    result.first = tick(range.lower);
    result.last = tick(range.upper);
    result.threshold = model.threshold;
    result.bits = model.bits;
    for (const auto &x : model.fixed)
        result.fixed.push_back(tick(x));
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
    const bool sampled = options.sampling.precision != OutlinePrecision::exact;
    const auto user_position = [&](std::size_t i, const MeasureInterval &range) {
        const auto inverse = space.preimage(i, r.location->normalized[i]);
        return MeasureInterval{std::max(inverse.lower, range.lower), std::min(inverse.upper, range.upper)};
    };
    if (!options.machine) {
        if (sampled)
            std::cout << (options.lattice ? "lattice " : "sampled ") << sampling_label(options.sampling)
                      << "  vertices " << r.vertices << "  ";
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
    const auto schema = options.lattice ? "glyphometry.lattice-deviation/1" :
                        sampled ? "glyphometry.sampled-deviation/1" : "glyphometry.deviation/1";
    json::object report{{"schema", schema},
                        {"sha256", font.font().sha256()},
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
    if (options.sampling.precision != OutlinePrecision::exact)
        throw std::invalid_argument("Plan requires the continuous model");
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
    const auto options = parse(args, "fit");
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

template<class Integer>
Integer exact_grid(const Rational &value, unsigned scale, const char *message) {
    const Rational raw = value * scale;
    if (denominator(raw) != 1 || raw < std::numeric_limits<Integer>::min() || raw > std::numeric_limits<Integer>::max())
        throw std::invalid_argument(message);
    return raw.convert_to<Integer>();
}

GridBox clip_box(const std::array<Rational, 4> &box, unsigned scale) {
    const auto raw = [&](std::size_t index) {
        return exact_grid<std::int64_t>(box.at(index), scale, "Expected box edges on the selected 26.6 grid");
    };
    return GridBox{raw(0), raw(1), raw(2), raw(3)};
}

int atlas(const std::filesystem::path &path, std::span<const std::string> args) {
    const bool all = !args.empty() && args.front() == "--all";
    std::size_t count = 0;
    while (count < args.size() && !args[count].starts_with("--"))
        ++count;
    if (!all && !count)
        throw std::invalid_argument("Expected glyphs or --all");
    const auto options = parse(args.subspan(all ? 1 : count), "atlas");
    const auto &[tag, range] = *options.intervals.begin();

    const FixedFont font(path);
    const Font inventory(font.face());
    const auto axis_index = [&](const std::string &name) {
        for (std::size_t i = 0; i < font.axis_count(); ++i)
            if (font.axis(i).tag == name)
                return i;
        throw std::invalid_argument("Unknown axis " + name);
    };
    const auto user = [&](std::size_t axis, const Rational &value) {
        const auto raw = exact_grid<std::int32_t>(value, 65536, "Expected an exact signed 16.16 user coordinate");
        const auto &a = font.axis(axis);
        if (raw < a.minimum || raw > a.maximum)
            throw std::invalid_argument("Coordinate outside the design range of " + a.tag);
        return raw;
    };

    AtlasOptions scan;
    scan.axis = axis_index(tag);
    scan.range = {user(scan.axis, range.lower), user(scan.axis, range.upper)};
    if (scan.range.first > scan.range.last)
        throw std::invalid_argument("Reversed atlas axis interval");
    for (std::size_t i = 0; i < font.axis_count(); ++i)
        scan.fixed.push_back(font.axis(i).default_value);
    for (const auto &[name, value] : options.fixed) {
        const auto index = axis_index(name);
        scan.fixed[index] = user(index, value);
    }
    scan.ppem_scale = options.sampling.ppem_scale;
    if (scan.ppem_scale > 65535u / inventory.units_per_em())
        throw std::invalid_argument("Invalid ppem scale for units per em");
    const auto scale = 64u * scan.ppem_scale;
    const auto padding = exact_grid<std::uint64_t>(
        options.padding.value_or(0), scale, "Expected nonnegative padding on the selected 26.6 grid");
    const Rational width = range.upper - range.lower;
    const auto span = options.span.value_or(width);
    if (span > width)
        throw std::invalid_argument("Requested span exceeds the atlas axis interval");
    const auto steps = exact_grid<std::uint32_t>(span, 65536, "Expected a nonnegative span on the 16.16 grid");

    std::optional<GridBox> frame;
    if (options.box)
        frame = clip_box(*options.box, scale);
    std::vector<AtlasSlot> slots;
    if (all) {
        slots.reserve(inventory.glyph_count());
        for (std::size_t i = 0; i < inventory.glyph_count(); ++i)
            slots.push_back({static_cast<GlyphId>(i), frame});
    } else {
        for (const auto &selector : args.first(count))
            slots.push_back({select(inventory, selector), frame});
    }

    constexpr auto large_budget = std::min<std::uint64_t>(16'000'000'000, std::numeric_limits<std::size_t>::max());
    const auto work = options.max_work.value_or(all ? static_cast<std::size_t>(large_budget) : 500'000'000);
    const auto result = atlas_profile(font, slots, scan, {.max_work = work});
    if (!result.profile) {
        if (result.stop_reason == StopReason::work_limit)
            throw Unsupported("Atlas work limit reached. Reduce the selection or raise --max-work");
        throw Unsupported("Atlas stopped at a resource limit");
    }
    auto request = query(options);
    request["max_work"] = work;
    return print_atlas(inventory, *result.profile, tag, std::move(request),
                       {padding, std::uint64_t{steps} + 1, options.machine, options.ci});
}

void print_clip(const VariableFont &font, const FixedGlyph &glyph, const Options &options,
                const ClipOptions &range, const ClipProfile &profile) {
    const auto id = glyph.glyph_id();
    json::array runs;
    if (!options.machine)
        std::cout << "gid " << id << "  " << profile.outside << " of " << profile.vertices << " ticks outside\n";
    for (const auto &[first, last, sides] : profile.runs) {
        json::array names;
        if (sides.left) names.emplace_back("left");
        if (sides.bottom) names.emplace_back("bottom");
        if (sides.right) names.emplace_back("right");
        if (sides.top) names.emplace_back("top");
        if (options.machine)
            runs.push_back(json::object{{"first", first}, {"last", last}, {"sides", std::move(names)}});
        else
            std::cout << first << ".." << last << ' ' << json::serialize(names) << '\n';
    }
    const auto report_box = [&](const char *label, const std::optional<GridBox> &box) -> json::value {
        if (!box)
            return nullptr;
        const auto [l, b, r, t] = *box;
        const auto units = [&](auto n) { return Rational(n, glyph.scale()).str(); };
        if (!options.machine)
            std::cout << label << ' ' << units(l) << ' ' << units(b) << ' ' << units(r) << ' ' << units(t) << '\n';
        return json::array{units(l), units(b), units(r), units(t)};
    };
    auto frame = report_box("frame", profile.frame);
    auto envelope = report_box("envelope", profile.envelope);
    if (options.machine)
        std::cout << json::serialize(json::object{
            {"schema", "glyphometry.clip/1"}, {"sha256", font.font().sha256()}, {"gid", id},
            {"units_per_em", glyph.units_per_em()}, {"query", query(options)}, {"scale", glyph.scale()},
            {"first", range.first}, {"last", range.last}, {"vertices", profile.vertices},
            {"mode", options.box ? "box" : "endpoints"}, {"frame", std::move(frame)},
            {"outside", profile.outside}, {"envelope", std::move(envelope)}, {"runs", std::move(runs)}}) << '\n';
}

int clip(const VariableFont &font, const std::string &selector, const Options &options) {
    const auto range = lattice_slice(slice(font.space(), options));
    const bool all = selector == "--all";
    const std::size_t first = all ? 0 : select(font.font(), selector);
    const std::size_t end = all ? font.font().glyph_count() : first + 1;
    ClipOptions scan{range.axis, range.first, range.last, range.fixed, std::nullopt};
    std::size_t affected = 0, outside = 0;
    for (auto i = first; i < end; ++i) {
        const auto glyph = font.fixed_glyph(static_cast<GlyphId>(i), options.sampling.ppem_scale);
        if (options.box && !scan.box)
            scan.box = clip_box(*options.box, glyph.scale());
        const auto result = clip_profile(glyph, scan);
        if (!result.profile)
            throw Unsupported("Incomplete clipping query at glyph " + std::to_string(i));
        const auto &profile = *result.profile;
        affected += profile.outside != 0;
        outside += profile.outside;
        if (!all || options.machine || profile.outside)
            print_clip(font, glyph, options, scan, profile);
        if (!std::cout)
            throw std::runtime_error("Cannot write clip report");
    }
    if (all) {
        if (options.machine)
            std::cout << json::serialize(json::object{
                {"schema", "glyphometry.clip-summary/1"}, {"sha256", font.font().sha256()},
                {"query", query(options)}, {"mode", options.box ? "box" : "endpoints"},
                {"glyphs", end}, {"affected", affected}, {"outside", outside}}) << '\n';
        else
            std::cout << affected << " of " << end << " glyphs outside (" << outside << " instances)\n";
    }
    return options.ci && affected ? 1 : 0;
}

int deviations(const VariableFont &font, const std::string &selector, const Options &options) {
    const auto model = slice(font.space(), options);
    const auto lattice = options.lattice ? lattice_slice(model) : LatticeOptions{};
    const bool sampled = options.sampling.precision != OutlinePrecision::exact;
    std::vector<AxisSample> additional;
    for (const auto &[tag, values] : options.knots) {
        const auto it = std::find_if(model.ranges.begin(), model.ranges.end(), [&](const AxisInterval &range) {
            return font.space().axes()[range.axis].tag == tag;
        });
        if (it == model.ranges.end())
            throw std::invalid_argument("Expected a varying axis for --normalized-knot");
        for (const auto &x : values)
            additional.push_back({it->axis, x});
    }
    const bool all = selector == "--all";
    const std::size_t first = all ? 0 : select(font.font(), selector);
    const std::size_t end = all ? font.font().glyph_count() : first + 1;
    std::size_t above = 0;
    for (auto i = first; i < end; ++i) {
        const auto id = static_cast<GlyphId>(i);
        const auto result = [&] {
            if (options.lattice)
                return lattice_deviation(font.fixed_glyph(id, options.sampling.ppem_scale), lattice);
            const auto glyph = font.glyph(id);
            if (sampled)
                return sampled_deviation(glyph, model, options.sampling, additional);
            return interpolation_deviation(glyph, model);
        }();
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
        if (options.machine) {
            const auto schema = options.lattice ? "glyphometry.lattice-deviation-summary/1" :
                                sampled ? "glyphometry.sampled-deviation-summary/1" : "glyphometry.deviation-summary/1";
            std::cout << json::serialize(json::object{{"schema", schema},
                                                      {"sha256", font.font().sha256()}, {"query", query(options)},
                                                      {"threshold", options.threshold.str()},
                                                      {"glyphs", end}, {"above", above}}) << '\n';
        } else {
            if (sampled)
                std::cout << (options.lattice ? "lattice " : "sampled ") << sampling_label(options.sampling) << "  ";
            std::cout << end << " glyphs  " << above << " above threshold\n";
        }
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
    if (args[0] == "atlas") {
        const int status = atlas(args[1], args.subspan(2));
        std::cout.flush();
        if (!std::cout)
            throw std::runtime_error("Cannot write atlas report");
        return status;
    }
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
        const auto options = parse(args.subspan(3), args[0]);
        if (args[0] == "plan")
            plan(font, args[2], options);
        else if (args[0] == "clip")
            status = clip(font, args[2], options);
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
