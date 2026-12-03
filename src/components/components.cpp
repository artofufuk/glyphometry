#include <glyphometry/components.hpp>
#include <glyphometry/verifier.hpp>
#include <algorithm>
#include <set>
#include <stdexcept>

namespace glyphometry {
Point Affine::apply(const Point &p) const { return {xx * p.x + yx * p.y + dx, xy * p.x + yy * p.y + dy}; }
Affine compose(const Affine &a, const Affine &b) {
    auto offset = a.apply({b.dx, b.dy});
    return {a.xx * b.xx + a.yx * b.xy,
            a.xy * b.xx + a.yy * b.xy,
            a.xx * b.yx + a.yx * b.yy,
            a.xy * b.yx + a.yy * b.yy,
            offset.x,
            offset.y};
}
namespace {
void require(bool valid, const char *message) {
    if (!valid)
        throw std::invalid_argument(message);
}
bool bounded(const Rational &r, std::size_t bits = 512) {
    auto n = numerator(r), d = denominator(r);
    if (n < 0)
        n = -n;
    return (!n || boost::multiprecision::msb(n) < bits) && boost::multiprecision::msb(d) < bits;
}
bool bounded(const Affine &t) {
    return bounded(t.xx) && bounded(t.xy) && bounded(t.yx) && bounded(t.yy) && bounded(t.dx) && bounded(t.dy);
}
void validate_host(const Outline &o, const ComponentGraph &g) {
    require(o.units_per_em > 0 && !o.frame.empty() && o.frame.size() <= 512, "Invalid snapshot frame");
    require(o.contours.size() <= 4096, "Snapshot contour limit");
    std::size_t pieces = 0;
    for (const auto &c : o.contours) {
        require(!c.empty() && c.size() <= 32768 - pieces, "Snapshot segment limit or empty contour");
        pieces += c.size();
        for (std::size_t i = 0; i < c.size(); ++i) {
            const auto &s = c[i];
            require(s.size() >= 2 && s.size() <= 4, "Invalid snapshot primitive");
            require(!c[(i + 1) % c.size()].empty() && s.back() == c[(i + 1) % c.size()].front(),
                    "Open snapshot contour");
            for (const Point &p : s)
                require(bounded(p.x) && bounded(p.y), "Snapshot coordinate limit");
        }
    }
    require(g.instances.size() <= 4096 && bounded(g.root_placement), "Snapshot component limit");
    using Path = std::vector<unsigned>;
    struct Parent {
        const Affine *transform;
        std::size_t begin, end, next;
        unsigned children{};
    };
    std::map<Path, Parent> tree;
    tree.emplace(Path{}, Parent{&g.root_placement, 0, o.contours.size(), 0});
    for (const auto &node : g.instances) {
        require(!node.path.empty() && node.path.size() <= 32 && bounded(node.local) && bounded(node.placed) &&
                    bounded(node.encoded_offset.x) && bounded(node.encoded_offset.y),
                "Invalid component path or transform");
        auto parent_path = node.path;
        parent_path.pop_back();
        auto it = tree.find(parent_path);
        require(it != tree.end(), "Missing component parent");
        auto &parent = it->second;
        require(node.path.back() == parent.children && node.contour_begin == parent.next &&
                    node.contour_begin <= node.contour_end && node.contour_end <= parent.end,
                "Overlapping, missing or unordered component range");
        require(node.placed == compose(*parent.transform, node.local), "Component transform mismatch");
        ++parent.children;
        parent.next = node.contour_end;
        require(tree.emplace(node.path,
                             Parent{&node.placed, node.contour_begin, node.contour_end, node.contour_begin})
                    .second,
                "Duplicate component path");
    }
    for (const auto &[path, parent] : tree)
        require(!parent.children || parent.next == parent.end, "Incomplete child coverage");
}
bool hash_string(const std::string &s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}
const ComponentInstance *selected_component(const SourcedOutline &o, std::vector<std::size_t> indices) {
    if (indices.empty() || o.components.evidence != GraphEvidence::stored_components)
        return {};
    std::sort(indices.begin(), indices.end());
    if (indices.back() >= o.outline.contours.size() ||
        indices.back() - indices.front() != indices.size() - 1 ||
        std::adjacent_find(indices.begin(), indices.end()) != indices.end())
        return {};
    const ComponentInstance *chosen = nullptr;
    for (const auto &node : o.components.instances) {
        if (node.contour_begin == indices.front() && node.contour_end == indices.back() + 1 &&
            (!chosen || node.path.size() > chosen->path.size()))
            chosen = &node;
    }
    return chosen;
}
std::optional<DotPair> dot_pair(const SourcedOutline &s, const std::vector<std::size_t> &l,
                                const std::vector<std::size_t> &r, const ComparisonLimits &limits,
                                std::stop_token stop) {
    auto left = selected_component(s, l), right = selected_component(s, r);
    if (!left || !right)
        return {};
    Point delta{right->placed.dx - left->placed.dx, right->placed.dy - left->placed.dy};
    auto from = select_contours(s.outline, l);
    for (auto &contour : from.contours)
        for (auto &segment : contour)
            for (auto &point : segment) {
                point.x += delta.x;
                point.y += delta.y;
            }
    return DotPair{delta, compare_region(from, select_contours(s.outline, r), limits, stop)};
}
std::optional<Affine> inverse(const Affine &t) {
    const Rational det = t.xx * t.yy - t.xy * t.yx;
    if (det == 0)
        return {};
    Affine inv{t.yy / det, -t.xy / det, -t.yx / det, t.xx / det, 0, 0};
    const auto offset = inv.apply({-t.dx, -t.dy});
    inv.dx = offset.x;
    inv.dy = offset.y;
    return inv;
}
Outline unplace(Outline part, const Affine &inv) {
    for (auto &c : part.contours)
        for (auto &s : c)
            for (auto &p : s)
                p = inv.apply(p);
    return part;
}
std::optional<StoredPartComparison> compare_local(const SourcedOutline &a, const SourcedOutline &b,
                                                  const PartMapping &p, const ComparisonLimits &limits,
                                                  std::stop_token stop) {
    const auto *left = selected_component(a, p.before);
    const auto *right = selected_component(b, p.after);
    if (!left || !right || a.outline.frame != b.outline.frame ||
        a.outline.units_per_em != b.outline.units_per_em || stop.stop_requested())
        return {};
    auto il = inverse(left->placed), ir = inverse(right->placed);
    if (!il || !ir)
        return {};
    auto local_a = unplace(select_contours(a.outline, p.before), *il);
    auto local_b = unplace(select_contours(b.outline, p.after), *ir);
    auto shape = compare_region(local_a, local_b, limits, stop);
    const bool identical = shape.decision == Decision::proved_equal && local_a.contours == local_b.contours;
    auto t = compose(right->placed, *il);
    PoseChange pose = PoseChange::affine;
    if (t == Affine{})
        pose = PoseChange::identical;
    else if (t.xx == 1 && t.yy == 1 && t.xy == 0 && t.yx == 0)
        pose = PoseChange::translation;
    else if (t.xx > 0 && t.yy > 0 && t.xy == 0 && t.yx == 0)
        pose = PoseChange::positive_axis_scale_and_offset;
    return StoredPartComparison{left->placed, right->placed, std::move(t), pose, std::move(shape), identical};
}
bool bind(const SourcedOutline &s, const GlyphBinding &b) {
    return s.source.sha256 == b.sha256 && s.source.gid == b.gid &&
           (!b.selection || s.source.selection == *b.selection);
}
bool assign(const std::vector<std::size_t> &indices, std::vector<bool> &used) {
    if (indices.empty())
        return false;
    for (auto i : indices) {
        if (i >= used.size() || used[i])
            return false;
        used[i] = true;
    }
    return true;
}
} // namespace

SourcedOutline host_snapshot(Outline o, GlyphId gid, SelectionContext selection, ComponentGraph g) {
    validate_host(o, g);
    require(!selection.method.empty() && selection.method.size() <= 512 && selection.script.size() <= 512 &&
                selection.language.size() <= 512 && selection.features.size() <= 256 &&
                selection.axis_location.size() <= 64,
            "Invalid snapshot selection metadata");
    for (const auto &f : selection.features)
        require(f.size() <= 128, "Oversized feature");
    for (const auto &[tag, value] : selection.axis_location)
        require(tag.size() == 4 && bounded(value), "Invalid axis location");
    if (selection.upstream_font_sha256)
        require(hash_string(*selection.upstream_font_sha256), "Invalid upstream font hash");
    g.evidence = g.instances.empty() ? GraphEvidence::unavailable : GraphEvidence::host_attestation;
    GlyphSource source;
    source.sha256 = verification::canonical_outline_hash(o);
    source.gid = gid;
    source.selection = std::move(selection);
    return SourcedOutline(std::move(o), std::move(source), std::move(g));
}
Outline select_contours(const Outline &o, const std::vector<std::size_t> &indices) {
    Outline part{o.units_per_em, o.frame, {}};
    std::vector<bool> used(o.contours.size());
    for (auto i : indices) {
        require(i < used.size() && !used[i], "Invalid or duplicate contour index");
        used[i] = true;
        part.contours.push_back(o.contours[i]);
    }
    return part;
}
Outline rescale_upem(const Outline &o, unsigned target) {
    require(target > 0 && o.units_per_em > 0, "UPM must be positive");
    const Rational scale = Rational(target) / o.units_per_em;
    Outline result = o;
    result.units_per_em = target;
    for (auto &c : result.contours)
        for (auto &s : c)
            for (auto &p : s) {
                p.x *= scale;
                p.y *= scale;
            }
    return result;
}
SourceRelation compare_component_sources(const SourcedOutline &a, const std::vector<std::size_t> &ai,
                                         const SourcedOutline &b, const std::vector<std::size_t> &bi) {
    auto left = selected_component(a, ai), right = selected_component(b, bi);
    if (!left || !right)
        return SourceRelation::unavailable;
    if (a.source.sha256 != b.source.sha256)
        return SourceRelation::distinct_font_files;
    return left->source_gid == right->source_gid ? SourceRelation::same_file_same_gid
                                                 : SourceRelation::same_file_distinct_gid;
}
Explanation explain_components(const SourcedOutline &a, const SourcedOutline &b, const ComponentManifest &m,
                               const ComparisonLimits &limits, std::stop_token stop) {
    Explanation evidence;
    evidence.whole = compare_region(a.outline, b.outline, limits, stop);
    if (!bind(a, m.before) || !bind(b, m.after)) {
        evidence.mapping = MappingStatus::binding_mismatch;
        return evidence;
    }
    if (m.parts.empty())
        return evidence;
    const PartMapping *left = nullptr;
    const PartMapping *right = nullptr;
    std::set<PartRole> roles;
    std::vector<bool> used_a(a.outline.contours.size()), used_b(b.outline.contours.size());
    for (const auto &part : m.parts) {
        if (!roles.insert(part.role).second || !assign(part.before, used_a) || !assign(part.after, used_b) ||
            !bounded(part.translation.x, limits.max_coordinate_bits) ||
            !bounded(part.translation.y, limits.max_coordinate_bits) ||
            (part.role == PartRole::body && part.translation != Point{})) {
            evidence.mapping = MappingStatus::invalid;
            return evidence;
        }
        if (part.role == PartRole::left_dot)
            left = &part;
        if (part.role == PartRole::right_dot)
            right = &part;
    }
    const bool complete = std::find(used_a.begin(), used_a.end(), false) == used_a.end() &&
                          std::find(used_b.begin(), used_b.end(), false) == used_b.end();
    evidence.mapping = complete ? MappingStatus::complete : MappingStatus::incomplete;
    bool body_identical = false, body_changed = false, all_marks_identical = true;
    bool translated = false, has_mark = false, dots_match = true;
    for (const auto &p : m.parts) {
        Outline from = select_contours(a.outline, p.before), to = select_contours(b.outline, p.after);
        auto raw = compare_region(from, to, limits, stop);
        auto aligned = raw;
        if (p.translation != Point{}) {
            for (auto &c : from.contours)
                for (auto &s : c)
                    for (auto &pt : s) {
                        pt.x += p.translation.x;
                        pt.y += p.translation.y;
                    }
            aligned = compare_region(from, to, limits, stop);
        }
        // Exact directed records also preserve winding and multiplicity under recomposition.
        bool records = aligned.decision == Decision::proved_equal && from.contours == to.contours;
        if (p.role == PartRole::body) {
            body_identical = records;
            body_changed = raw.decision == Decision::proved_different;
        } else {
            has_mark = true;
            all_marks_identical &= records;
            translated |= p.translation != Point{};
            if (p.role == PartRole::left_dot || p.role == PartRole::right_dot)
                dots_match &= records;
        }
        evidence.parts.push_back({p.role, std::move(raw), std::move(aligned), p.translation, records,
                                  compare_component_sources(a, p.before, b, p.after),
                                  compare_local(a, b, p, limits, stop)});
    }
    if (left && right) {
        evidence.before_dot_pair = dot_pair(a, left->before, right->before, limits, stop);
        evidence.after_dot_pair = dot_pair(b, left->after, right->after, limits, stop);
        evidence.before_dot_sources = compare_component_sources(a, left->before, a, right->before);
        evidence.after_dot_sources = compare_component_sources(b, left->after, b, right->after);
        if (dots_match)
            evidence.right_minus_left_translation =
                Point{right->translation.x - left->translation.x, right->translation.y - left->translation.y};
    }
    const bool explicit_roles = std::all_of(m.parts.begin(), m.parts.end(), [](const auto &p) {
        return p.evidence == RoleEvidence::user_mapping;
    });
    if (!complete || !explicit_roles || !has_mark || stop.stop_requested())
        return evidence;
    // Source-local shape and stored poses are independently observable when each mark
    // selects an entire nonsingular stored component. Leave flattened marks unresolved.
    if (body_identical && evidence.whole.decision == Decision::proved_different) {
        bool all_fixed_pose = true, any_local_difference = false, all_local_records = true,
             any_pose_change = false;
        for (const auto &part : evidence.parts) {
            if (part.role == PartRole::body)
                continue;
            if (!part.stored) {
                all_fixed_pose = false;
                all_local_records = false;
                continue;
            }
            const auto &record = *part.stored;
            const bool different = record.local_shape.decision == Decision::proved_different;
            all_fixed_pose &=
                record.pose_change == PoseChange::identical && (different || record.identical_local_records);
            any_local_difference |= different;
            all_local_records &= record.identical_local_records;
            any_pose_change |= record.pose_change != PoseChange::identical;
        }
        if (all_fixed_pose && any_local_difference)
            evidence.attribution = Attribution::only_mark_source_shape;
        if (all_local_records && any_pose_change)
            evidence.attribution = Attribution::only_mark_component_transform;
    }
    if (!all_marks_identical)
        return evidence;
    if (evidence.whole.decision == Decision::proved_different) {
        if (body_identical && translated)
            evidence.attribution = Attribution::only_mark_translation;
        if (body_changed && !translated)
            evidence.attribution = Attribution::only_body_change;
    } else if (body_identical && !translated && evidence.whole.decision == Decision::proved_equal)
        evidence.attribution = Attribution::unchanged;
    return evidence;
}
} // namespace glyphometry
