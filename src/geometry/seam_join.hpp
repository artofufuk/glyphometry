#pragma once

#include "comparison_budget.hpp"
#include <glyphometry/glyph_math.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>

namespace glyphometry::detail {

struct SeamCandidate {
    Segment parent;
    // Empty when both adjacent pieces are constant, admitting any cut in (0, 1).
    std::optional<Rational> parameter;
};

inline std::size_t seam_previous(const Outline &outline, std::size_t contour, std::size_t seam) {
    if (contour >= outline.contours.size() || outline.contours[contour].size() < 2 ||
        seam >= outline.contours[contour].size())
        throw StopReason::invalid_outline;
    return seam ? seam - 1 : outline.contours[contour].size() - 1;
}

inline void raise_segment_to(Segment &piece, std::size_t size, const ComparisonBudget &cost) {
    while (piece.size() < size) {
        piece = elevate(piece);
        for (std::size_t i = 1; i + 1 < piece.size(); ++i) {
            cost.bounded(piece[i].x);
            cost.bounded(piece[i].y);
        }
    }
}

inline bool constant_segment(const Segment &segment) {
    return std::all_of(segment.begin() + 1, segment.end(),
                       [&](const Point &p) { return p == segment.front(); });
}

inline bool segment_matches_replay(const Segment &source, const Segment &replay, const ComparisonBudget &cost) {
    if (source.size() == replay.size())
        return source == replay;
    auto raised = source;
    raise_segment_to(raised, replay.size(), cost);
    return raised == replay;
}

inline std::pair<Segment, Segment> split_bounded(const Segment &segment, const Rational &cut,
                                                 const ComparisonBudget &cost) {
    const auto lerp = [&](const Point &a, const Point &b) -> Point {
        const auto coord = [&](const Rational &u, const Rational &v) {
            return cost.bounded(u + cost.bounded(cost.bounded(v - u) * cut));
        };
        return {coord(a.x, b.x), coord(a.y, b.y)};
    };
    Segment row = segment, left{segment.front()}, right{segment.back()};
    while (row.size() > 1) {
        for (std::size_t i = 0; i + 1 < row.size(); ++i)
            row[i] = lerp(row[i], row[i + 1]);
        row.pop_back();
        left.push_back(row.front());
        right.push_back(row.back());
    }
    std::reverse(right.begin(), right.end());
    return {std::move(left), std::move(right)};
}

inline std::optional<SeamCandidate> join_seam(const Segment &a, const Segment &b, ComparisonBudget &cost) {
    cost.visit();
    if (constant_segment(a) && constant_segment(b)) {
        if (a.back() != b.front())
            return std::nullopt;
        return SeamCandidate{a.size() >= b.size() ? a : b, std::nullopt};
    }
    Rational t;
    auto parent = join_polynomial(a, b, cost, &t);
    if (!parent)
        return std::nullopt;
    // The Taylor test compares polynomial maps independent of stored degree.
    // Keep the higher degree so replay covers both pieces by elevation.
    raise_segment_to(*parent, b.size(), cost);
    return SeamCandidate{std::move(*parent), std::move(t)};
}

inline bool replay_seam(const Segment &a, const Segment &b, const Segment &parent, const Rational &cut,
                        const ComparisonBudget &cost) {
    cost.visit();
    const auto halves = split_bounded(parent, cut, cost);
    return segment_matches_replay(a, halves.first, cost) && segment_matches_replay(b, halves.second, cost);
}

} // namespace glyphometry::detail
