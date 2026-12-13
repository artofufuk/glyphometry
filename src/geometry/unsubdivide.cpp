#include <glyphometry/unsubdivide.hpp>
#include "seam_join.hpp"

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
    const auto previous = detail::seam_previous(base, contour, seam);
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
    return previous;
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
            const auto &path = source.contours[contour];
            auto candidate = detail::join_seam(path[previous], path[seam], cost);
            if (!candidate)
                return result;
            if (candidate->parameter) {
                if (cut && *cut != *candidate->parameter)
                    return result;
                cut = std::move(candidate->parameter);
            }
            parents.push_back(std::move(candidate->parent));
        }

        // Replay the one common split, including on constant masters.
        // Copy the complete outlines only after every control agrees.
        if (!cut)
            cut = cost.bounded(Rational(1, 2));
        for (std::size_t m = 0; m < masters.size(); ++m) {
            const auto &path = masters[m].contours[contour];
            if (!detail::replay_seam(path[previous], path[seam], parents[m], *cut, cost))
                return result;
        }

        std::vector<Outline> edited;
        edited.reserve(masters.size());
        const auto count = result.stats.left_segments - 1;
        for (std::size_t m = 0; m < masters.size(); ++m) {
            cost.visit(count);
            auto &path = edited.emplace_back(masters[m]).contours[contour];
            path[previous] = std::move(parents[m]);
            path.erase(path.begin() + static_cast<Contour::difference_type>(seam));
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
