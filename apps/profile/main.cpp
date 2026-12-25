#include "sha256.hpp"
#include "manifest.hpp"
#include <fstream>
#include <glyphometry/font.hpp>
#include <glyphometry/gaps.hpp>
#include <glyphometry/measure.hpp>
#ifdef GLYPHOMETRY_PROFILE_REPLAY
#include <glyphometry/measure_evidence.hpp>
#endif
#include <glyphometry/profile.hpp>
#include <iostream>
#include <set>

namespace j = boost::json;
using namespace glyphometry;
using namespace glyphometry::profile;
namespace {
std::string string(const j::value &v) { return std::string(v.as_string()); }

j::object manifest(const char *path, std::string &hash) {
  std::ifstream file(path, std::ios::binary);
  if (!file)
    throw std::runtime_error("Cannot open manifest");
  std::string bytes(1024 * 1024 + 1, '\0');
  file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (file.bad() || !file.eof())
    throw std::runtime_error("Manifest read or size limit");
  bytes.resize(static_cast<std::size_t>(file.gcount()));
  hash = glyphometry::detail::sha256(
      {reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()});
  return manifest_io::parse(bytes);
}
Mapping key(std::string_view text) {
  // The JSON parser has validated UTF-8. Each operand selects a single scalar.
  if (text.empty())
    throw std::invalid_argument("Empty character key");
  unsigned lead = static_cast<unsigned char>(text.front());
  unsigned size = lead < 128 ? 1 : lead < 224 ? 2 : lead < 240 ? 3 : 4;
  if (text.size() != size)
    throw std::invalid_argument("Expected one Unicode character");
  unsigned value = lead & (size == 1 ? 127 : 127 >> size);
  for (unsigned i = 1; i < size; ++i)
    value = (value << 6) | (static_cast<unsigned char>(text[i]) & 63);
  return {value};
}
struct Selection {
  std::optional<Outline> outline;
  j::object record;
  std::string status;
};
class Inputs {
  const Font &font_;
  const j::object &assignments_;

public:
  Inputs(const Font &font, const j::object &parts)
      : font_(font), assignments_(parts) {}
  Selection get(const j::value &item) const {
    const auto &pair = item.as_array();
    if (pair.size() != 2)
      throw std::invalid_argument("Selection needs a character and a role");
    auto glyph = string(pair.at(0)), part = string(pair.at(1));
    Selection out{{},
                  {{"character", glyph},
                   {"part", part},
                   {"gid", nullptr},
                   {"contours", nullptr},
                   {"source", part == "whole" ? "static_cmap"
                                              : "explicit_contour_manifest"}},
                  "ok"};
    auto it = font_.mappings().find(key(glyph));
    if (it == font_.mappings().end()) {
      out.status = "missing_glyph";
      return out;
    }
    out.record["gid"] = it->second;
    Outline whole;
    try {
      whole = font_.outline(it->second);
    } catch (const Unsupported &) {
      out.status = "unsupported_reader";
      return out;
    }
    if (part == "whole") {
      out.outline = std::move(whole);
      return out;
    }
    auto roles = assignments_.if_contains(glyph);
    if (!roles) {
      out.status = "missing_role";
      return out;
    }
    const auto selected = manifest_io::select_role(
        roles->as_object(), it->second, whole.contours.size(), part);
    if (!selected) {
      out.status = "missing_role";
      return out;
    }
    Outline result{whole.units_per_em, whole.frame, {}};
    for (auto i : *selected)
      result.contours.push_back(whole.contours[i]);
    out.record["contours"] = j::value_from(*selected);
    out.outline = std::move(result);
    return out;
  }
};
struct Value {
  std::optional<Interval> interval{};
  std::string status = "ok";
  std::optional<std::size_t> proof{};
};
Value missing(std::string why) { return {{}, std::move(why), {}}; }
Value ratio(const Interval &a, const Interval &b) {
  auto v = positive_ratio(a, b);
  return v ? Value{v, "ok", {}} : missing("denominator_includes_zero");
}
class Evaluator {
  MeasureLimits limits_;
  std::string font_hash_, mapping_;
  std::size_t evidence_bytes_{};
  std::map<std::pair<std::string, std::string>, Value> areas_;
  Value area(const Selection &input, const Selection *reference) {
    auto id = std::make_pair(j::serialize(input.record),
                             reference ? j::serialize(reference->record) : "");
    if (auto it = areas_.find(id); it != areas_.end())
      return it->second;
    const auto &b = *input.outline;
    Outline empty{b.units_per_em, b.frame, {}};
    auto result =
        measure_regions(reference ? *reference->outline : empty, b, limits_);
    if (!result.certificate)
      return missing("area_budget_or_input_limit");
    const auto &r =
        result.certificate->regions[static_cast<std::size_t>(RegionOp::added)]
            .area;
    Value measured{Interval{r.lower, r.upper}, "ok", {}};
#ifdef GLYPHOMETRY_PROFILE_REPLAY
    verification::Inputs bound;
    bound.left.raw = reference ? *reference->outline : empty;
    bound.right.raw = b;
    bound.left.glyph = reference ? id.second : "empty-reference";
    bound.right.glyph = id.first;
    if (reference)
      bound.left.source_sha256 = font_hash_;
    bound.right.source_sha256 = font_hash_;
    bound.mapping = mapping_;
    bound.comparison_upm = b.units_per_em;
    auto inputs = verification::encode_inputs(bound);
    auto proof = verification::encode_measure(bound, *result.certificate);
    auto replay = verification::verify_serialized(inputs, proof);
    if (!replay.accepted)
      return missing("area_certificate_rejected");
    constexpr std::size_t max_evidence = 16 * 1024 * 1024;
    if (inputs.size() + proof.size() > max_evidence - evidence_bytes_)
      return missing("profile_evidence_budget");
    evidence_bytes_ += inputs.size() + proof.size();
    measured.proof = certificates.size();
    certificates.emplace_back(
        j::object{{"inputs", j::parse(inputs)}, {"evidence", j::parse(proof)}});
#endif
    return areas_.emplace(std::move(id), std::move(measured)).first->second;
  }

public:
  j::array certificates;
  Evaluator(MeasureLimits limits, std::string font_hash, std::string mapping)
      : limits_(limits), font_hash_(std::move(font_hash)),
        mapping_(std::move(mapping)) {}
  Value apply(const std::string &op, const Selection &a, const Selection *b) {
    if (!a.outline)
      return missing(a.status);
    if (b && !b->outline)
      return missing("reference_" + b->status);
    if (op == "section_unavailable")
      return missing("section_method_unavailable");
    if (op == "connection_unknown")
      return missing("topology_unresolved");
    if (op == "alternate_reference_pending")
      return missing("reference_policy_unimplemented");
    if (op == "area")
      return area(a, nullptr);
    if (op == "visible_added" && b)
      return area(a, b);
    auto x = trace_extents(*a.outline);
    if (!x)
      return missing("empty_trace");
    if (op == "bbox_fill") {
      auto w = subtract(x->xmax, x->xmin), h = subtract(x->ymax, x->ymin);
      auto filled = area(a, nullptr);
      if (!filled.interval)
        return filled;
      return ratio(*filled.interval, {w.lower * h.lower, w.upper * h.upper});
    }
    if (!b)
      throw std::invalid_argument("Missing measurement reference");
    auto y = trace_extents(*b->outline);
    if (!y)
      return missing("empty_reference_trace");
    if (op == "width_ratio")
      return ratio(subtract(x->xmax, x->xmin), subtract(y->xmax, y->xmin));
    if (op == "height_ratio")
      return ratio(subtract(x->ymax, x->ymin), subtract(y->ymax, y->ymin));
    if (op == "base_difference")
      return {subtract(x->ymin, y->ymin)};
    if (op == "horizontal_spacing")
      return {subtract(x->xmin, y->xmax)};
    if (op == "descender_ratio")
      return ratio(depth_below_baseline(x->ymin),depth_below_baseline(y->ymin));
    if (op == "area_ratio") {
      auto u = area(a, nullptr), v = area(*b, nullptr);
      if (!u.interval)
        return u;
      if (!v.interval)
        return v;
      return ratio(*u.interval, *v.interval);
    }
    if (op == "vertical_gap") {
      auto gap = local_vertical_clearance(*b->outline, *a.outline);
      if (!gap.bounds)
        return missing(std::string(gap_status_name(gap.status)));
      return {Interval{gap.bounds->lower, gap.bounds->upper}};
    }
    throw std::invalid_argument("Unknown measurement operation");
  }
};
std::string csv(const j::value &v) {
  auto s = v.is_null() ? "" : v.is_string() ? string(v) : j::serialize(v);
  std::string quoted = "\"";
  for (char c : s) {
    if (c == '"')
      quoted += '"';
    quoted += c;
  }
  return quoted + '"';
}
void check_identity(const Font &font, const j::object &profile, const j::object &parts) {
  if (profile.at("schema") != "glyphometry.tr-profile/1" ||
      profile.at("id") != "tr-morphology/1" ||
      profile.at("selection") != "preferred_static_cmap" ||
      profile.at("normalization") != "raw_design_units" ||
      parts.at("schema") != "glyphometry.parts/1" ||
      string(parts.at("font_sha256")) != font.sha256())
    throw std::invalid_argument("Incompatible profile or font identity");
}
MeasureLimits read_limits(const j::object &budget) {
  MeasureLimits limits;
  limits.max_depth = manifest_io::natural<unsigned>(budget.at("area_depth"));
  limits.curve_depth = manifest_io::natural<unsigned>(budget.at("curve_depth"));
  limits.max_cells = manifest_io::natural<std::size_t>(budget.at("max_cells"));
  limits.max_work = manifest_io::natural<std::size_t>(budget.at("max_work"));
  if (limits.max_depth > 8 || limits.curve_depth > 4 ||
      limits.max_cells > 16385 || limits.max_work > 2000000)
    throw std::invalid_argument("Profile budget exceeds maximum");
  return limits;
}
void check_unit(const j::object &def) {
  static const std::map<std::string,std::string> units{
    {"area","font_unit^2"},{"visible_added","font_unit^2"},{"width_ratio","ratio"},
    {"height_ratio","ratio"},{"area_ratio","ratio"},{"bbox_fill","ratio"},
    {"descender_ratio","ratio"},{"alternate_reference_pending","ratio"},
    {"base_difference","font_unit"},{"horizontal_spacing","font_unit"},
    {"vertical_gap","font_unit"},{"section_unavailable","font_unit"},
    {"connection_unknown","relation"}};
  if (string(def.at("unit")) != units.at(string(def.at("operation"))))
    throw std::invalid_argument("Measurement unit disagrees with operation");
}
// The fields that every row of a report repeats.
struct Source {
  const Font &font;
  const j::value &profile;
  const std::string &profile_sha256, &parts_sha256;
};
j::object make_row(const Source &from, const j::object &def, const Selection &a,
                   const std::optional<Selection> &b, const Value &value) {
  j::object row{{"profile", from.profile},
                {"definition", def.at("id")},
                {"group", def.at("area")},
                {"operation", def.at("operation")},
                {"font_sha256", from.font.sha256()},
                {"units_per_em", from.font.units_per_em()},
                {"profile_sha256", from.profile_sha256},
                {"parts_sha256", from.parts_sha256},
                {"context", "preferred_static_cmap"},
                {"selection", a.record},
                {"reference", b ? j::value(b->record) : j::value(nullptr)},
                {"unit", def.at("unit")},
                {"status", value.status},
                {"lower", nullptr},
                {"upper", nullptr},
                {"interval_width", nullptr},
                {"verification", value.proof ? "verified"
                                 : value.status == "area_certificate_rejected"
                                     ? "rejected"
                                     : "not_run"},
                {"area_certificate",
                 value.proof ? j::value(*value.proof) : j::value(nullptr)}};
  if (value.interval) {
    row["lower"] = value.interval->lower.str();
    row["upper"] = value.interval->upper.str();
    row["interval_width"] =
        Rational(value.interval->upper - value.interval->lower).str();
    row["status"] =
        value.interval->lower == value.interval->upper ? "exact" : "bounded";
  }
  return row;
}
void write_csv(std::ostream &out, const j::array &rows) {
  const std::vector<std::string> fields{
      "profile",        "definition",     "group",
      "operation",      "font_sha256",    "units_per_em",
      "context",        "selection",      "reference",
      "unit",           "status",         "lower",
      "upper",          "interval_width", "verification",
      "profile_sha256", "parts_sha256",   "area_certificate"};
  for (std::size_t i = 0; i < fields.size(); ++i)
    out << (i ? "," : "") << fields[i];
  out << '\n';
  for (const auto &v : rows) {
    for (std::size_t i = 0; i < fields.size(); ++i)
      out << (i ? "," : "") << csv(v.at(fields[i]));
    out << '\n';
  }
}
} // namespace

int main(int argc, char **argv) try {
  if (argc != 5)
    throw std::invalid_argument(
        "Usage: glyphometry-profile FONT PROFILE.json PARTS.json json|csv");
  const Font font(argv[1]);
  std::string definition_hash, parts_hash;
  const auto profile = manifest(argv[2], definition_hash),
             parts = manifest(argv[3], parts_hash);
  check_identity(font, profile, parts);
  const auto &budget = profile.at("budget").as_object();
  const auto limits = read_limits(budget);
  Inputs inputs(font, parts.at("assignments").as_object());
  Evaluator evaluate(limits, font.sha256(), definition_hash + "/" + parts_hash);
  const Source source{font, profile.at("id"), definition_hash, parts_hash};
  j::array rows;
  std::size_t observed = 0;
  std::set<std::string> seen;
  for (const auto &item : profile.at("rows").as_array()) {
    const auto &def = item.as_object();
    check_unit(def);
    if (!seen.insert(string(def.at("id"))).second || seen.size() > 1024)
      throw std::invalid_argument("Invalid profile inventory");
    auto a = inputs.get(def.at("select"));
    std::optional<Selection> b;
    if (auto ref = def.if_contains("reference"))
      b = inputs.get(*ref);
    auto value =
        evaluate.apply(string(def.at("operation")), a, b ? &*b : nullptr);
    observed += value.interval.has_value();
    rows.push_back(make_row(source, def, a, b, value));
  }
  std::string format = argv[4];
  if (format == "json") {
    j::object doc{{"schema", "glyphometry.profile-report/1"},
                  {"budget", budget},
                  {"targets", profile.at("targets")},
                  {"references", profile.at("references")},
                  {"scheduled", rows.size()},
                  {"observed", observed},
                  {"missing", rows.size() - observed},
                  {"area_certificates", std::move(evaluate.certificates)},
                  {"rows", std::move(rows)}};
    std::cout << j::serialize(doc) << '\n';
  } else if (format == "csv") {
    write_csv(std::cout, rows);
  } else
    throw std::invalid_argument("Expected json or csv");
  return std::cout ? 0 : 2;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 2;
}
