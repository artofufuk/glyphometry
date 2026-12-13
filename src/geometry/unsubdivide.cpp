#include <glyphometry/unsubdivide.hpp>
#include <glyphometry/glyph_math.hpp>
#include "comparison_budget.hpp"

#include <algorithm>
#include <utility>

namespace glyphometry {
namespace {
using detail::ComparisonBudget;

std::size_t validate(std::span<const Outline> masters, std::size_t contour, std::size_t seam,
                     const ComparisonBudget &cost) {
    if (masters.empty())
        throw StopReason::incompatible_masters;
    const auto &base = masters.front();
    const auto count = cost.validate_input(base);
    cost.stats.left_segments = count;
    if (contour >= base.contours.size() || base.contours[contour].size() < 2 ||
        seam >= base.contours[contour].size())
        throw StopReason::invalid_outline;
    for (const auto &other : masters.subspan(1)) {
        cost.validate_input(other);
        if (other.units_per_em != base.units_per_em)
            throw StopReason::incompatible_units;
        if (other.frame != base.frame)
            throw StopReason::incompatible_frames;
        if (other.contours.size() != base.contours.size())
            throw StopReason::incompatible_masters;
        for (std::size_t c = 0; c < base.contours.size(); ++c) {
            const auto &a = base.contours[c], &b = other.contours[c];
            if (a.size() != b.size())
                throw StopReason::incompatible_masters;
            for (std::size_t i = 0; i < a.size(); ++i)
                if (a[i].size() != b[i].size())
                    throw StopReason::incompatible_masters;
        }
    }
    if (count - 1 > cost.limits.max_certificate_pieces / masters.size())
        throw StopReason::certificate_limit;
    return seam ? seam - 1 : base.contours[contour].size() - 1;
}

void raise_to(Segment &piece, std::size_t size, const ComparisonBudget &cost) {
    while (piece.size() < size) {
        piece = elevate(piece);
        for (std::size_t i = 1; i + 1 < piece.size(); ++i) {
            cost.bounded(piece[i].x);
            cost.bounded(piece[i].y);
        }
    }
}

bool constant(const Segment &s) {
    return std::all_of(s.begin() + 1, s.end(), [&](const Point &p) { return p == s.front(); });
}

bool matches(const Segment &source, const Segment &replay, const ComparisonBudget &cost) {
    if (source.size() == replay.size())
        return source == replay;
    auto raised = source;
    raise_to(raised, replay.size(), cost);
    return raised == replay;
}

} // namespace

UnsubdivideResult unsubdivide(std::span<const Outline> masters, std::size_t contour, std::size_t seam,
                              const ComparisonLimits &limits, std::stop_token stop) {
    UnsubdivideResult result;
    ComparisonBudget cost{limits, stop, result.stats};
    try {
        const auto previous = validate(masters, contour, seam, cost);
        std::optional<Rational> cut;
        std::vector<Segment> parents;
        parents.reserve(masters.size());
        for (const auto &source : masters) {
            cost.visit();
            const auto &path = source.contours[contour];
            const auto &a = path[previous], &b = path[seam];
            // A constant parent is invariant under every choice of cut.
            if (constant(a) && constant(b)) {
                parents.push_back(a.size() >= b.size() ? a : b);
                continue;
            }
            Rational t;
            auto parent = detail::join_polynomial(a, b, cost, &t);
            if (!parent || (cut && *cut != t))
                return result;
            cut = std::move(t);
            // The Taylor test compares polynomial maps independent of
            // stored degree. Keep the higher degree for the editor.
            raise_to(*parent, b.size(), cost);
            parents.push_back(std::move(*parent));
        }

        // Replay the one common split, including on constant masters.
        // Copy the complete outlines only after every control agrees.
        if (!cut)
            cut = cost.bounded(Rational(1, 2));
        for (std::size_t m = 0; m < masters.size(); ++m) {
            cost.visit();
            const auto &path = masters[m].contours[contour];
            const auto halves = split(parents[m], *cut);
            if (!matches(path[previous], halves.first, cost) || !matches(path[seam], halves.second, cost))
                return result;
        }

        std::vector<Outline> edited;
        edited.reserve(masters.size());
        const auto count = result.stats.left_segments - 1;
        for (std::size_t m = 0; m < masters.size(); ++m) {
            cost.visit(count);
            auto &path = edited.emplace_back(masters[m]).contours[contour];
            path[previous] = std::move(parents[m]);
            path.erase(path.begin() + seam);
        }
        cost.visit();
        result.stats.right_segments = count;
        result.stats.certificate_pieces = count * masters.size();
        result.parameter = std::move(cut);
        result.masters = std::move(edited);
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}
} // namespace glyphometry
