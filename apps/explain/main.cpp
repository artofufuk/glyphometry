#include "component_manifest.hpp"
#include <glyphometry/font.hpp>
#include <glyphometry/gaps.hpp>
#include <glyphometry/verifier.hpp>
#include <boost/json.hpp>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <utility>

namespace {
using namespace glyphometry;
namespace j = boost::json;
const char *label(PartRole r) {
    switch (r) {
    case PartRole::body:
        return "body";
    case PartRole::left_dot:
        return "left_dot";
    case PartRole::right_dot:
        return "right_dot";
    case PartRole::mark:
        return "mark";
    }
    throw std::logic_error("Unknown role");
}
const char *label(SourceRelation r) {
    switch (r) {
    case SourceRelation::same_file_same_gid:
        return "same_file_same_gid";
    case SourceRelation::same_file_distinct_gid:
        return "same_file_distinct_gid";
    case SourceRelation::distinct_font_files:
        return "distinct_font_files";
    case SourceRelation::unavailable:
        return "unavailable";
    }
    throw std::logic_error("Unknown source relation");
}
const char *label(MappingStatus r) {
    switch (r) {
    case MappingStatus::complete:
        return "complete";
    case MappingStatus::incomplete:
        return "incomplete";
    case MappingStatus::missing:
        return "missing";
    case MappingStatus::binding_mismatch:
        return "binding_mismatch";
    case MappingStatus::invalid:
        return "invalid";
    }
    throw std::logic_error("Unknown mapping status");
}
const char *label(Attribution r) {
    switch (r) {
    case Attribution::only_mark_source_shape:
        return "only_mark_source_shape";
    case Attribution::only_mark_component_transform:
        return "only_mark_component_transform";
    case Attribution::partial:
        return "partial";
    case Attribution::unchanged:
        return "unchanged";
    case Attribution::only_mark_translation:
        return "only_mark_translation";
    case Attribution::only_body_change:
        return "only_body_change";
    }
    throw std::logic_error("Unknown attribution");
}
j::array pair(const Point &p) { return {p.x.str(), p.y.str()}; }
j::array affine(const Affine &t) {
    return {t.xx.str(), t.xy.str(), t.yx.str(), t.yy.str(), t.dx.str(), t.dy.str()};
}
j::object source(const SourcedOutline &s) {
    const auto &g = s.components;
    j::array nodes;
    for (const auto &n : g.instances) {
        j::object node{{"gid", n.source_gid},
                       {"path", j::value_from(n.path)},
                       {"contours", j::array{n.contour_begin, n.contour_end}},
                       {"local", affine(n.local)},
                       {"placed", affine(n.placed)},
                       {"flags", n.flags}};
        if (n.attachment)
            node["encoded_points"] = j::array{n.attachment->parent, n.attachment->child};
        else
            node["encoded_xy"] = pair(n.encoded_offset);
        nodes.emplace_back(std::move(node));
    }
    const auto &ctx = s.source.selection;
    return {{"sha256", s.source.sha256},
            {"outline_sha256", verification::canonical_outline_hash(s.outline)},
            {"gid", s.source.gid},
            {"unicode_mappings", j::value_from(s.source.unicode_mappings)},
            {"stored_name", s.source.stored_name ? j::value(*s.source.stored_name) : j::value(nullptr)},
            {"format", s.source.format == SourceFormat::truetype_glyf ? "truetype_glyf"
                       : s.source.format == SourceFormat::cff2       ? "cff2"
                                                                     : "cff1"},
            {"selection", j::object{{"method", ctx.method},
                                    {"script", ctx.script},
                                    {"language", ctx.language},
                                    {"features", j::value_from(ctx.features)},
                                    {"upstream_verification", "not_run"}}},
            {"upm", s.outline.units_per_em},
            {"frame", s.outline.frame},
            {"component_evidence", g.evidence == GraphEvidence::stored_components ? "stored_components"
                                   : g.evidence == GraphEvidence::simple_glyph    ? "simple_glyph"
                                                                                  : "unavailable"},
            {"root_placement", affine(g.root_placement)},
            {"instances", nodes}};
}
j::value enclosing(const SourcedOutline &outline, const std::vector<std::size_t> &valid_indices) {
    if (valid_indices.empty())
        return nullptr;
    const auto [lo, hi] = std::minmax_element(valid_indices.begin(), valid_indices.end());
    const ComponentInstance *chosen = nullptr;
    for (const auto &node : outline.components.instances) {
        if (node.contour_begin <= *lo && *hi < node.contour_end &&
            (!chosen || chosen->path.size() < node.path.size()))
            chosen = &node;
    }
    if (!chosen)
        return nullptr;
    return j::object{{"gid", chosen->source_gid},
                     {"path", j::value_from(chosen->path)},
                     {"whole_instance", chosen->contour_end - chosen->contour_begin == valid_indices.size()}};
}
j::object region(const RegionResult &r) {
    const char *d = r.decision == Decision::proved_equal       ? "proved_equal"
                    : r.decision == Decision::proved_different ? "proved_different"
                                                               : "inconclusive";
    j::object out{{"decision", d},
                  {"method", r.detail.method},
                  {"input_status", r.input_status == InputStatus::supported ? "supported"
                                   : r.input_status == InputStatus::invalid ? "invalid"
                                                                            : "unsupported"},
                  {"stop_reason", r.stop_reason == StopReason::none ? "none" : r.detail.method},
                  {"verification", "not_run"}};
    if (r.detail.witness)
        out["witness"] = pair(*r.detail.witness);
    if (r.detail.winding)
        out["winding"] = j::array{(*r.detail.winding)[0], (*r.detail.winding)[1]};
    return out;
}
j::value stored(const std::optional<StoredPartComparison> &record) {
    if (!record)
        return nullptr;
    const char *pose = "affine";
    if (record->pose_change == PoseChange::identical)
        pose = "identical";
    if (record->pose_change == PoseChange::translation)
        pose = "translation";
    if (record->pose_change == PoseChange::positive_axis_scale_and_offset)
        pose = "positive_axis_scale_and_offset";
    return j::object{{"before_pose", affine(record->before_pose)},
                     {"after_pose", affine(record->after_pose)},
                     {"before_to_after", affine(record->before_to_after)},
                     {"pose_change", pose},
                     {"local_shape", region(record->local_shape)},
                     {"identical_local_records", record->identical_local_records}};
}
j::value dot_pair(const std::optional<DotPair> &dots) {
    if (!dots)
        return nullptr;
    return j::object{{"right_origin_minus_left_origin", pair(dots->right_origin_minus_left_origin)},
                     {"shape_under_origin_translation", region(dots->shape_under_origin_translation)}};
}
template <class T> j::object gap(const T &result, const char *unit) {
    j::object out{{"status", gap_status_name(result.status)},
                  {"unit", unit},
                  {"verification", "not_run"},
                  {"bounds", nullptr}};
    if (result.bounds)
        out["bounds"] = j::array{result.bounds->lower.str(), result.bounds->upper.str()};
    return out;
}
j::object gaps(const SourcedOutline &s, const std::vector<std::size_t> &body,
               const std::vector<std::size_t> &mark) {
    const auto b = select_contours(s.outline, body), m = select_contours(s.outline, mark);
    return {{"raw_trace_distance_squared", gap(raw_trace_distance_squared(b, m), "font_units_squared")},
            {"local_vertical_clearance", gap(local_vertical_clearance(b, m), "font_units")}};
}
int run(const char *old_file, const char *new_file, const char *manifest) {
    std::ifstream f(manifest, std::ios::binary | std::ios::ate);
    const auto size = f.tellg();
    if (size < 0 || size > 65536)
        throw std::runtime_error("Cannot read manifest within 64 KiB limit");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    f.seekg(0);
    if (!f.read(bytes.data(), size))
        throw std::runtime_error("Manifest read failed");
    auto m = cli::parse_component_manifest(bytes);
    const auto a = Font(old_file).sourced_outline(m.before.gid, *m.before.selection);
    const auto b = Font(new_file).sourced_outline(m.after.gid, *m.after.selection);
    auto e = explain_components(a, b, m);
    j::object out{{"schema", "glyphometry.component-explanation/1"},
                  {"fill", "regularized_nonzero"},
                  {"coordinate_unit", "raw_font_units"},
                  {"role_evidence", "user_manifest"},
                  {"before", source(a)},
                  {"after", source(b)},
                  {"whole_raw", region(e.whole)},
                  {"mapping", label(e.mapping)},
                  {"attribution", label(e.attribution)},
                  {"before_dot_pair", dot_pair(e.before_dot_pair)},
                  {"after_dot_pair", dot_pair(e.after_dot_pair)},
                  {"before_dot_sources", label(e.before_dot_sources)},
                  {"after_dot_sources", label(e.after_dot_sources)},
                  {"right_minus_left_translation", e.right_minus_left_translation
                                                       ? j::value(pair(*e.right_minus_left_translation))
                                                       : j::value(nullptr)}};
    j::array parts;
    const PartMapping *body = nullptr;
    for (const auto &p : m.parts)
        if (p.role == PartRole::body)
            body = &p;
    for (std::size_t i = 0; i < e.parts.size(); ++i) {
        const auto &row = e.parts[i];
        const auto &p = m.parts[i];
        j::object item{{"role", label(row.role)},
                       {"before_contours", j::value_from(p.before)},
                       {"after_contours", j::value_from(p.after)},
                       {"before_enclosing_instance", enclosing(a, p.before)},
                       {"after_enclosing_instance", enclosing(b, p.after)},
                       {"raw", region(row.raw)},
                       {"translation", pair(row.translation)},
                       {"under_translation", region(row.under_translation)},
                       {"stored_component_comparison", stored(row.stored)},
                       {"directed_records_match", row.directed_records_match},
                       {"source_relation", label(row.source_relation)}};
        if (row.role != PartRole::body && body) {
            item["before_gaps"] = gaps(a, body->before, p.before);
            item["after_gaps"] = gaps(b, body->after, p.after);
        }
        parts.emplace_back(std::move(item));
    }
    out["parts"] = std::move(parts);
    std::cout << j::serialize(out) << '\n';
    return e.mapping == MappingStatus::invalid || e.mapping == MappingStatus::binding_mismatch ? 2 : 0;
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc != 4)
            throw std::invalid_argument("usage: glyphometry-explain BEFORE.ttf AFTER.ttf MANIFEST.json");
        return run(argv[1], argv[2], argv[3]);
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
