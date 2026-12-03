#include <glyphometry/font.hpp>
#include <glyphometry/gaps.hpp>
#include <algorithm>
#include <iostream>
#include <stdexcept>
namespace {
using namespace glyphometry;
void check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}
template <class F> void rejected(F fn, const char *msg) {
    try {
        fn();
    } catch (const std::invalid_argument &) {
        return;
    }
    throw std::runtime_error(msg);
}
GlyphBinding bind(const SourcedOutline &s) { return {s.source.sha256, s.source.gid, s.source.selection}; }
void move(Contour &c, Point delta) {
    for (auto &s : c)
        for (auto &p : s) {
            p.x += delta.x;
            p.y += delta.y;
        }
}
void reverse(Contour &c) {
    std::reverse(c.begin(), c.end());
    for (auto &s : c)
        std::reverse(s.begin(), s.end());
}
void test(const std::filesystem::path &dir) {
    Font old(dir / "before.ttf"), next(dir / "after.ttf");
    const auto a = old.sourced_outline(old.mappings().at({0xd6})), b = next.sourced_outline(5);
    check(a.source.sha256 == "f7650f688b27e1b6e9c0cd7953e32a809b173f9cd9282c2dcdda5339d79b86f3",
          "Fixture A hash");
    check(b.source.sha256 == "bef7107612cfc45bc6a11c0a7a14fef5560140a993442bf70cd0a2241aaf3491",
          "Fixture B hash");
    check(!a.source.stored_name && a.source.unicode_mappings == std::vector<Mapping>{{0xd6}},
          "Source metadata");
    check(a.outline.contours == old.outline(5).contours && a.outline.contours.size() == 4,
          "Flattened compatibility");
    check(a.components.instances.size() == 4, "Graph size");
    const auto &dot = a.components.instances[3];
    check(dot.path == std::vector<unsigned>{1, 1} && dot.source_gid == 2 && dot.contour_begin == 3 &&
              dot.contour_end == 4 && dot.placed.dx == 260 && dot.placed.dy == 580 && dot.local.dx == 180 &&
              dot.local.dy == 0 && dot.encoded_offset == Point{180, 0},
          "Nested node translation and coverage");
    ComponentManifest m{bind(a),
                        bind(b),
                        {{PartRole::body, {0, 1}, {0, 1}, {}},
                         {PartRole::left_dot, {2}, {2}, {0, 30}},
                         {PartRole::right_dot, {3}, {3}, {20, 30}}}};
    const auto e = explain_components(a, b, m);
    check(e.whole.decision == Decision::proved_different && e.mapping == MappingStatus::complete &&
              e.attribution == Attribution::only_mark_translation &&
              e.right_minus_left_translation == Point{20, 0},
          "Attribution or relative layout");
    check(e.before_dot_sources == SourceRelation::same_file_same_gid &&
              e.after_dot_sources == SourceRelation::same_file_distinct_gid &&
              e.parts[0].source_relation == SourceRelation::distinct_font_files,
          "File-local source identity");
    for (std::size_t i = 0; i < 3; ++i) {
        check(e.parts[i].raw.decision == (i ? Decision::proved_different : Decision::proved_equal) &&
                  e.parts[i].under_translation.decision == Decision::proved_equal,
              "Raw or aligned part");
    }
    for (auto input : {&a, &b}) {
        auto body = select_contours(input->outline, {0, 1});
        int clearance = (input == &a) ? 80 : 110;
        int truth = clearance * clearance;
        for (std::size_t index : {2, 3}) {
            auto mark = select_contours(input->outline, {index});
            auto raw = raw_trace_distance_squared(body, mark);
            check(raw.bounds && raw.bounds->lower <= truth && truth <= raw.bounds->upper,
                  "Raw distance enclosure");
            auto vertical = local_vertical_clearance(body, mark);
            check(vertical.bounds && vertical.bounds->lower == clearance &&
                      vertical.bounds->upper == clearance,
                  "Vertical gap with counter");
        }
    }
    auto limited = m;
    limited.parts.pop_back();
    check(explain_components(a, b, limited).attribution == Attribution::partial, "Incomplete scope");
    limited = m;
    limited.parts[1].evidence = RoleEvidence::candidate_hypothesis;
    check(explain_components(a, b, limited).attribution == Attribution::partial,
          "Candidate role overclaimed");
    limited = m;
    limited.parts[1].before = {0};
    check(explain_components(a, b, limited).mapping == MappingStatus::invalid, "Duplicate coverage");
    limited = m;
    limited.before.gid = 1;
    check(explain_components(a, b, limited).mapping == MappingStatus::binding_mismatch, "Wrong glyph");
    limited = m;
    limited.before.selection->language = "TRK";
    check(explain_components(a, b, limited).mapping == MappingStatus::binding_mismatch,
          "Wrong selection context");
    limited = m;
    limited.parts[1].translation = {0, 29};
    check(explain_components(a, b, limited).attribution != Attribution::only_mark_translation,
          "Wrong submitted transform");
    auto shape = Font(dir / "shape.ttf").sourced_outline(5);
    auto scale = Font(dir / "scale.ttf").sourced_outline(5);
    auto stationary = m;
    for (auto &part : stationary.parts)
        part.translation = {};
    stationary.after = bind(shape);
    auto shape_explanation = explain_components(a, shape, stationary);
    const auto &changed = shape_explanation.parts[2].stored;
    check(changed && changed->local_shape.decision == Decision::proved_different &&
              changed->pose_change == PoseChange::identical &&
              shape_explanation.attribution == Attribution::only_mark_source_shape,
          "Redrawn mark in unchanged stored pose");
    stationary.after = bind(scale);
    auto scale_explanation = explain_components(a, scale, stationary);
    const auto &resized = scale_explanation.parts[2].stored;
    check(resized && resized->local_shape.decision == Decision::proved_equal &&
              resized->pose_change == PoseChange::positive_axis_scale_and_offset &&
              resized->before_to_after.xx == Rational(3) / 2 &&
              resized->before_to_after.yy == Rational(3) / 2 &&
              scale_explanation.attribution == Attribution::only_mark_component_transform,
          "Scale stored on the instance must leave source shape equal");
    const auto fused = old.sourced_outline(6);
    check(fused.components.evidence == GraphEvidence::simple_glyph && fused.components.instances.empty() &&
              compare_component_sources(fused, {0}, a, {3}) == SourceRelation::unavailable,
          "Fused cedilla provenance");
    check(explain_components(fused, fused, {bind(fused), bind(fused), {}}).mapping == MappingStatus::missing,
          "Fused attribution requires a mapping");
    const auto h = host_snapshot(a.outline, 5, {}, a.components);
    check(h.components.evidence == GraphEvidence::host_attestation && h.source.sha256 != a.source.sha256 &&
              compare_component_sources(h, {2}, h, {3}) == SourceRelation::unavailable,
          "Host evidence trust boundary");
    auto graph = a.components;
    graph.instances.back().placed.dx += 1;
    rejected([&] { (void)host_snapshot(a.outline, 5, {}, graph); }, "Forged placed transform");
    graph = a.components;
    graph.instances[2].contour_begin = 1;
    rejected([&] { (void)host_snapshot(a.outline, 5, {}, graph); }, "Broken child range");
    auto broken = a.outline;
    broken.contours[0][0].pop_back();
    rejected([&] { (void)host_snapshot(broken); }, "Broken primitive accepted");
    auto body_change = a.outline;
    move(body_change.contours[0], {1, 0});
    move(body_change.contours[1], {1, 0});
    const auto k = host_snapshot(body_change);
    ComponentManifest hmap{bind(h), bind(k), m.parts};
    for (auto &part : hmap.parts)
        part.translation = {};
    check(explain_components(h, k, hmap).attribution == Attribution::only_body_change, "Only body changed");
    auto scaled = a.outline;
    for (auto &s : scaled.contours[2])
        for (auto &p : s)
            p.x = 80 + (p.x - 80) * 2;
    const auto k2 = host_snapshot(scaled);
    hmap.after = bind(k2);
    auto scaling = explain_components(h, k2, hmap);
    check(scaling.attribution == Attribution::partial &&
              scaling.parts[1].under_translation.decision == Decision::proved_different,
          "An x scale is not the submitted translation");
    // Reversing a part leaves its own filled region unchanged, but can change a composite fill.
    auto reversal = b.outline;
    reverse(reversal.contours[0]);
    reverse(reversal.contours[1]);
    const auto k3 = host_snapshot(reversal);
    hmap.after = bind(k3);
    hmap.parts = m.parts;
    check(explain_components(h, k3, hmap).attribution == Attribution::partial,
          "Direction lost during recomposition");
    auto cancellation = a.outline;
    cancellation.contours = {a.outline.contours[2], a.outline.contours[2]};
    reverse(cancellation.contours[1]);
    auto two_copies = cancellation;
    reverse(two_copies.contours[1]);
    const auto empty = host_snapshot(cancellation), painted = host_snapshot(two_copies);
    ComponentManifest cm{
        bind(empty), bind(painted), {{PartRole::body, {0}, {0}, {}}, {PartRole::mark, {1}, {1}, {}}}};
    auto changed_fill = explain_components(empty, painted, cm);
    check(changed_fill.whole.decision == Decision::proved_different &&
              changed_fill.attribution == Attribution::partial,
          "Cancellation misreported as unchanged");
    auto r = rescale_upem(a.outline, 333);
    check(r.contours[0][0][1].y == Rational(333) / 2 && rescale_upem(r, 1000).contours == a.outline.contours,
          "Exact UPM normalization");
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc != 2)
            throw std::invalid_argument("Need fixture directory");
        test(argv[1]);
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
