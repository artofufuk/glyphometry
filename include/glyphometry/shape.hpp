#pragma once

#include <glyphometry/font.hpp>

namespace glyphometry {

// A key describes closed polynomial paths up to a single invertible affine
// map, contour permutation, cyclic starts and simultaneous path reversal.
// Different keys need not imply different nonzero fills.
enum class ShapeStatus {
    complete,
    empty,
    collinear,
    invalid_input,
    incompatible_frame,
    limit,
    cancelled,
    unresolved,
    unsupported
};

struct ShapeKey {
    std::string sha256;
    std::size_t primitives{};
    std::size_t symmetries{};
};

struct ShapeKeyResult {
    ShapeStatus status = ShapeStatus::invalid_input;
    std::optional<ShapeKey> key;
    WorkStats stats{};
};

struct ShapeMap {
    // Transform left into right after expressing both in left design units.
    Affine transform;
    RepresentationProof proof;
};

struct ShapeComparison {
    ShapeStatus status = ShapeStatus::invalid_input;
    // A complete result lists all exact maps, preferring the identity and
    // translations. An empty list is conclusive only for a complete result.
    std::vector<ShapeMap> matches;
    WorkStats stats{};
};

// Keys are for indexing. Confirm a hit with match_shapes before treating
// two glyphs as the same drawing. Empty and rank-one inputs have no key.
[[nodiscard]] ShapeKeyResult shape_key(const Outline &input, const ComparisonLimits &limits = {},
                                       std::stop_token stop = {});

[[nodiscard]] ShapeComparison match_shapes(const Outline &left, const Outline &right,
                                           const ComparisonLimits &limits = {}, std::stop_token stop = {});

struct ShapeIndex {
    // Glyph ids are local to this font. Every id is in exactly one bucket
    // or in excluded. A bucket is a list of candidates, not a proof.
    std::string font_sha256;
    std::map<std::string, std::vector<GlyphId>> buckets;
    std::map<GlyphId, ShapeStatus> excluded;
};

// Per-glyph limits. Cancellation returns no index. Invalid fonts raise
// the same exceptions as Font::outline.
[[nodiscard]] std::optional<ShapeIndex> index_shapes(const Font &font, const ComparisonLimits &limits = {},
                                                     std::stop_token stop = {});

} // namespace glyphometry
