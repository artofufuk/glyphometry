#pragma once

#include "representation.hpp"
#include <cstdint>
#include <map>

namespace glyphometry {
using GlyphId = std::uint16_t;
using Mapping = std::vector<std::uint32_t>;

// OpenType affine order: (xx*x + yx*y + dx, xy*x + yy*y + dy).
struct Affine {
    Rational xx = 1, xy = 0, yx = 0, yy = 1, dx = 0, dy = 0;
    Point apply(const Point &p) const;
    friend bool operator==(const Affine &, const Affine &) = default;
};
Affine compose(const Affine &outer, const Affine &inner);

enum class SourceFormat { truetype_glyf, cff1, host_snapshot, cff2 };
enum class GraphEvidence { stored_components, simple_glyph, unavailable, host_attestation };
struct SelectionContext {
    std::string method = "explicit_gid";
    std::string script, language;
    std::vector<std::string> features;
    std::map<std::string, Rational> axis_location;
    std::optional<std::string> upstream_font_sha256;
    friend bool operator==(const SelectionContext &, const SelectionContext &) = default;
};
struct GlyphSource {
    SourceFormat format = SourceFormat::host_snapshot;
    std::string sha256; // Font bytes for a file, canonical outline for a host snapshot.
    GlyphId gid{};
    std::vector<Mapping> unicode_mappings;
    std::optional<std::string> stored_name;
    SelectionContext selection;
};
struct PointAttachment {
    std::uint16_t parent{}, child{}; // Stored point numbers before contour decomposition.
    friend bool operator==(const PointAttachment &, const PointAttachment &) = default;
};
struct ComponentInstance {
    GlyphId source_gid{};
    std::vector<unsigned> path;                 // Zero-based child ordinals from root.
    Affine local, placed;                       // Child to parent, child to final glyph frame.
    std::size_t contour_begin{}, contour_end{}; // Half-open range in flattened outline.
    std::uint16_t flags{};
    Point encoded_offset; // Raw xy arguments. Unused when attachment is present.
    std::optional<PointAttachment> attachment{};
};
struct ComponentGraph {
    GraphEvidence evidence = GraphEvidence::unavailable;
    Affine root_placement;
    std::vector<ComponentInstance> instances;
};

class SourcedOutline {
    SourcedOutline(Outline o, GlyphSource s, ComponentGraph g)
        : outline(std::move(o)), source(std::move(s)), components(std::move(g)) {}
    friend class Font;
    friend SourcedOutline host_snapshot(Outline, GlyphId, SelectionContext, ComponentGraph);

  public:
    const Outline outline;
    const GlyphSource source;
    const ComponentGraph components;
};

SourcedOutline host_snapshot(Outline outline, GlyphId gid = 0, SelectionContext selection = {},
                             ComponentGraph components = {});
Outline select_contours(const Outline &, const std::vector<std::size_t> &indices);
// Retains the original object. A new copy uses the exact scale target_upem / source_upem.
Outline rescale_upem(const Outline &, unsigned target_upem);

enum class PartRole { body, mark, left_dot, right_dot };
enum class RoleEvidence { user_mapping, candidate_hypothesis, host_reported_file_role };
struct PartMapping {
    PartRole role = PartRole::mark;
    std::vector<std::size_t> before, after;
    Point translation; // Explicit proposed transform from before to after, font units.
    RoleEvidence evidence = RoleEvidence::user_mapping;
};
struct GlyphBinding {
    std::string sha256;
    GlyphId gid{};
    std::optional<SelectionContext> selection;
};
struct ComponentManifest {
    GlyphBinding before, after;
    std::vector<PartMapping> parts;
};
enum class SourceRelation { same_file_same_gid, same_file_distinct_gid, distinct_font_files, unavailable };
enum class Attribution {
    partial,
    unchanged,
    only_mark_translation,
    only_body_change,
    only_mark_source_shape,
    only_mark_component_transform
};
enum class PoseChange { identical, translation, positive_axis_scale_and_offset, affine };
enum class MappingStatus { complete, incomplete, missing, binding_mismatch, invalid };
struct StoredPartComparison {
    Affine before_pose, after_pose, before_to_after;
    PoseChange pose_change;
    RegionResult local_shape;
    bool identical_local_records;
};
struct PartChange {
    PartRole role;
    RegionResult raw, under_translation;
    Point translation;
    bool directed_records_match = false;
    SourceRelation source_relation = SourceRelation::unavailable;
    std::optional<StoredPartComparison> stored;
};
struct DotPair {
    Point right_origin_minus_left_origin;
    RegionResult shape_under_origin_translation;
};
struct Explanation {
    RegionResult whole;
    MappingStatus mapping = MappingStatus::missing;
    Attribution attribution = Attribution::partial;
    std::vector<PartChange> parts;
    std::optional<Point> right_minus_left_translation;
    std::optional<DotPair> before_dot_pair, after_dot_pair;
    SourceRelation before_dot_sources = SourceRelation::unavailable;
    SourceRelation after_dot_sources = SourceRelation::unavailable;
};
SourceRelation compare_component_sources(const SourcedOutline &a, const std::vector<std::size_t> &ai,
                                         const SourcedOutline &b, const std::vector<std::size_t> &bi);
Explanation explain_components(const SourcedOutline &before, const SourcedOutline &after,
                               const ComponentManifest &, const ComparisonLimits &limits = {},
                               std::stop_token stop = {});
} // namespace glyphometry
