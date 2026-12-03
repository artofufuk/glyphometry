#include <boost/json.hpp>
#include <chrono>
#include <fstream>
#include <glyphometry/font.hpp>
#include <glyphometry/verifier.hpp>
#include <iostream>

namespace {
using namespace glyphometry;
namespace j = boost::json;
namespace v = verification;
using Clock = std::chrono::steady_clock;
const std::array<std::vector<std::size_t>, 3> ids{{{0, 1}, {3}, {2}}};
const std::array<PartRole, 3> roles{PartRole::body, PartRole::left_dot,
                                    PartRole::right_dot};
const std::array<std::string, 3> names{"body", "left_dot", "right_dot"};
const std::array<std::string, 6> cases{
    "both_marks", "unequal_marks",        "mark_scale",
    "body_only",  "rational_subdivision", "stored_source_only"};

Point interpolate(const Point &a, const Point &b) {
  return {(2 * a.x + b.x) / 3, (2 * a.y + b.y) / 3};
}
SourcedOutline fixture(const SourcedOutline &base, const Font &font,
                       unsigned k) {
  if (k == 2 || k == 5)
    return font.sourced_outline(k == 2 ? 154 : 153);
  auto o = base.outline;
  if (k == 4) {
    for (auto id : ids[0]) {
      Contour revised;
      for (const auto &s : o.contours[id]) {
        if (s.size() != 3)
          throw std::runtime_error("expected historic O quadratic");
        auto p = interpolate(s[0], s[1]), q = interpolate(s[1], s[2]),
             join = interpolate(p, q);
        revised.push_back({s[0], p, join});
        revised.push_back({join, q, s[2]});
      }
      o.contours[id] = std::move(revised);
    }
  } else {
    for (unsigned role = 0; role < 3; ++role) {
      Point d{};
      if (k == 3 && role == 0)
        d = {48, 0};
      if (k == 0 && role)
        d = {25, 70};
      if (k == 1 && role == 1)
        d = {-40, 60};
      if (k == 1 && role == 2)
        d = {65, 90};
      for (auto id : ids[role])
        for (auto &s : o.contours[id])
          for (auto &p : s) {
            p.x += d.x;
            p.y += d.y;
          }
    }
  }
  SelectionContext ctx;
  ctx.method = "fixture-derived-from-static-gid";
  ctx.upstream_font_sha256 = base.source.sha256;
  return host_snapshot(std::move(o), 152, std::move(ctx));
}
std::optional<Point> translation(const Outline &a, const Outline &b) {
  const auto &p = a.contours.front().front().front();
  const auto &q = b.contours.front().front().front();
  Point d{q.x - p.x, q.y - p.y};
  auto placed = a;
  for (auto &c : placed.contours)
    for (auto &s : c)
      for (auto &v : s) {
        v.x += d.x;
        v.y += d.y;
      }
  if (placed.contours != b.contours)
    return {};
  return d;
}
const char *attribution(Attribution a) {
  switch (a) {
  case Attribution::only_mark_translation:
    return "only_mark_translation";
  case Attribution::only_body_change:
    return "only_body_change";
  case Attribution::only_mark_component_transform:
    return "only_mark_component_transform";
  case Attribution::only_mark_source_shape:
    return "only_mark_source_shape";
  case Attribution::unchanged:
    return "unchanged";
  default:
    return "partial";
  }
}
j::array pair(const Point &p) { return {p.x.str(), p.y.str()}; }
v::Selection selection(const SourcedOutline &s,
                       const std::vector<std::size_t> &subset) {
  v::Selection r;
  r.raw = select_contours(s.outline, subset);
  r.source_sha256 = s.source.sha256;
  r.glyph = std::to_string(s.source.gid);
  r.snapshot_method = s.source.format == SourceFormat::host_snapshot
                          ? "controlled-host-snapshot"
                          : "unhinted-static-ttf-gid";
  return r;
}
j::object claim(const SourcedOutline &a, const SourcedOutline &b,
                const std::vector<std::size_t> &subset, const std::string &name,
                const Affine &t = {}) {
  v::Inputs in{selection(a, subset), selection(b, subset), 2048, name};
  in.left.transform = {t.xx, t.yx, t.xy, t.yy, t.dx, t.dy};
  auto prepared = v::prepare(in);
  const std::vector<Point> probes{{520, 1677}, {911, 1677}, {135, 746}};
  auto r = compare_region(prepared[0], prepared[1], {}, {}, probes);
  std::string cert;
  if (r.proof)
    cert = v::encode_representation(in, *r.proof);
  else if (r.decision == Decision::proved_different && r.detail.witness &&
           r.detail.winding)
    cert = v::encode_difference(in, *r.detail.witness, *r.detail.winding);
  else
    throw std::runtime_error(
        name + " has no replayable fill proof: " + r.detail.reason);
  return {{"scope", name},
          {"subset", j::value_from(subset)},
          {"decision",
           r.decision == Decision::proved_equal ? "equal" : "different"},
          {"producer_work", r.stats.work},
          {"inputs", j::parse(v::encode_inputs(in))},
          {"certificate", j::parse(cert)}};
}
j::object run(const SourcedOutline &a, const SourcedOutline &b,
              const std::string &id) {
  auto start = Clock::now();
  ComponentManifest m{{a.source.sha256, a.source.gid, {}},
                      {b.source.sha256, b.source.gid, {}},
                      {}};
  std::array<std::optional<Point>, 3> offsets;
  for (unsigned r = 0; r < 3; ++r) {
    offsets[r] = translation(select_contours(a.outline, ids[r]),
                             select_contours(b.outline, ids[r]));
    m.parts.push_back(
        {roles[r], ids[r], ids[r], r ? offsets[r].value_or(Point{}) : Point{}});
  }
  auto explained = explain_components(a, b, m);
  if (explained.mapping != MappingStatus::complete)
    throw std::runtime_error("incomplete fixture partition");
  auto missing = m;
  missing.parts.pop_back();
  auto rejected = explain_components(a, b, missing);
  if (rejected.mapping != MappingStatus::incomplete ||
      rejected.attribution != Attribution::partial)
    throw std::runtime_error("missing contour attributed");
  auto group = m;
  group.parts = {m.parts[0], {PartRole::mark, {2, 3}, {2, 3}, {}}};
  auto grouped = explain_components(a, b, group);
  const auto &mark = grouped.parts.at(1);
  const bool scale =
      mark.stored &&
      mark.stored->pose_change == PoseChange::positive_axis_scale_and_offset &&
      mark.stored->identical_local_records;
  const bool different_source =
      mark.source_relation == SourceRelation::same_file_distinct_gid;
  std::string label = attribution(explained.attribution);
  if (explained.attribution == Attribution::only_mark_translation &&
      offsets[1] != offsets[2])
    label = "unequal_mark_translations";
  if (scale &&
      grouped.attribution == Attribution::only_mark_component_transform)
    label = "only_mark_component_scale";
  if (explained.whole.decision == Decision::proved_equal &&
      a.outline.contours != b.outline.contours)
    label = "representation_only";
  if (different_source && a.outline.contours == b.outline.contours)
    label = "stored_mark_source_only";
  j::array claims, measured;
  claims.emplace_back(claim(a, b, {0, 1, 2, 3}, "whole"));
  for (unsigned r = 0; r < 3; ++r) {
    claims.emplace_back(claim(a, b, ids[r], names[r] + "_raw"));
    Affine t;
    if (offsets[r]) {
      t.dx = offsets[r]->x;
      t.dy = offsets[r]->y;
    } else if (r && scale)
      t = mark.stored->before_to_after;
    claims.emplace_back(claim(a, b, ids[r], names[r] + "_aligned", t));
    if (offsets[r])
      measured.emplace_back(pair(*offsets[r]));
    else
      measured.emplace_back(nullptr);
  }
  j::object stored{{"same_file_distinct_mark_gid", different_source}};
  for (auto [key, s] : {std::pair{"before", &a}, std::pair{"after", &b}})
    if (s->components.evidence == GraphEvidence::stored_components) {
      auto &n = s->components.instances.at(1);
      stored[key] =
          j::object{{"mark_gid", n.source_gid},
                    {"path", j::value_from(n.path)},
                    {"range", j::array{n.contour_begin, n.contour_end}},
                    {"pose", j::array{n.placed.xx.str(), n.placed.xy.str(),
                                      n.placed.yx.str(), n.placed.yy.str(),
                                      n.placed.dx.str(), n.placed.dy.str()}}};
    }
  auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
                     Clock::now() - start)
                     .count();
  return {{"id", id},
          {"derived_classification", label},
          {"three_role_attribution", attribution(explained.attribution)},
          {"grouped_mark_attribution", attribution(grouped.attribution)},
          {"measured_directed_translations", measured},
          {"two_roles_only_mapping", "incomplete"},
          {"two_roles_only_attribution", "partial"},
          {"stored", stored},
          {"producer_us", elapsed},
          {"claims", claims}};
}
} // namespace
int main(int argc, char **argv) try {
  if (argc != 4)
    throw std::runtime_error(
        "usage: real_control_producer HISTORICAL.TTF CONTROLS.TTF REPORT.JSON");
  Font original(argv[1]), derived(argv[2]);
  auto base = original.sourced_outline(152),
       copy = derived.sourced_outline(152);
  if (original.mappings().at({0xd6}) != 152 ||
      base.outline.contours != copy.outline.contours ||
      base.outline.contours.size() != 4)
    throw std::runtime_error("base fixture mismatch");
  j::array rows;
  for (unsigned k = 0; k < cases.size(); ++k) {
    auto after = fixture(base, derived, k);
    rows.emplace_back(run(k == 2 || k == 5 ? copy : base, after, cases[k]));
  }
  j::object report{
      {"schema", "glyphometry.real-control-report/1"},
      {"population", "controlled changes derived from real font geometry"},
      {"library_version", NATURAL_CONTROL_VERSION},
      {"upstream_font_sha256", original.sha256()},
      {"fixture_font_sha256", derived.sha256()},
      {"role_mapping", j::object{{"body", j::array{0, 1}},
                                 {"left_dot", j::array{3}},
                                 {"right_dot", j::array{2}}}},
      {"max_work_per_comparison", ComparisonLimits{}.max_work},
      {"cases", rows}};
  std::ofstream out(argv[3], std::ios::binary);
  out.exceptions(std::ios::badbit | std::ios::failbit);
  out << j::serialize(report) << '\n';
  out.close();
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
