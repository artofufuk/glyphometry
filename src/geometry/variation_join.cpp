#include <glyphometry/variation_join.hpp>
#include "seam_join.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace glyphometry {
namespace {

using detail::ComparisonBudget;

struct OutlineTopology {
    unsigned units_per_em{};
    std::string frame;
    std::vector<std::vector<std::size_t>> degrees;
};

OutlineTopology capture_topology(const Outline &outline) {
    OutlineTopology topology{outline.units_per_em, outline.frame, {}};
    topology.degrees.reserve(outline.contours.size());
    for (const auto &contour : outline.contours) {
        auto &row = topology.degrees.emplace_back();
        row.reserve(contour.size());
        for (const auto &segment : contour)
            row.push_back(segment.size());
    }
    return topology;
}

void verify_topology(const Outline &outline, const OutlineTopology &expected) {
    if (outline.units_per_em != expected.units_per_em)
        throw StopReason::incompatible_units;
    if (outline.frame != expected.frame)
        throw StopReason::incompatible_frames;
    if (outline.contours.size() != expected.degrees.size())
        throw StopReason::incompatible_masters;
    for (std::size_t c = 0; c < outline.contours.size(); ++c) {
        const auto &contour = outline.contours[c];
        const auto &row = expected.degrees[c];
        if (contour.size() != row.size())
            throw StopReason::incompatible_masters;
        for (std::size_t s = 0; s < contour.size(); ++s)
            if (contour[s].size() != row[s])
                throw StopReason::incompatible_masters;
    }
}

void check_coordinate_bits(const Rational &value, const ComparisonBudget &budget) {
    const auto bits = detail::bit_size(value);
    budget.stats.max_input_bits = std::max(budget.stats.max_input_bits, bits);
    if (bits > budget.limits.max_coordinate_bits)
        throw StopReason::coordinate_bits;
}

} // namespace

VariationJoin variation_join(const VariableGlyph &glyph, std::span<const MeasureInterval> box,
                             std::size_t contour, std::size_t seam, std::size_t max_vertices,
                             const ComparisonLimits &limits, std::stop_token stop) {
    if (box.size() != glyph.axis_count())
        throw std::invalid_argument("Expected one interval per variation axis");

    VariationJoin result;
    ComparisonBudget budget{limits, stop, result.stats};
    try {
        budget.visit();
        if (!max_vertices)
            throw StopReason::work_limit;
        for (const auto &[lo, hi] : box) {
            budget.visit();
            check_coordinate_bits(lo, budget);
            check_coordinate_bits(hi, budget);
        }

        // Exact unhinted TrueType controls are piecewise multi-affine on each
        // cell of glyph.partition(box) with fixed contour/segment topology.
        // Degree elevation and de Casteljau splitting at a fixed rational cut
        // are linear in controls, so vertex agreement extends by multilinear
        // combination to every point of every cell.
        budget.visit(glyph.evaluation_work());
        const auto knots = glyph.partition(box);

        std::size_t total_vertices = 1;
        for (const auto &axis : knots) {
            if (axis.empty())
                throw StopReason::work_limit;
            for (const auto &k : axis) {
                budget.visit();
                check_coordinate_bits(k, budget);
            }
            if (total_vertices > max_vertices / axis.size())
                throw StopReason::work_limit;
            total_vertices *= axis.size();
        }

        std::vector<std::size_t> indices(knots.size(), 0);
        std::vector<Rational> location(knots.size());
        for (std::size_t axis = 0; axis < knots.size(); ++axis)
            location[axis] = knots[axis][0];

        std::optional<OutlineTopology> topology;
        std::size_t previous = 0;
        std::optional<Rational> cut;
        std::vector<Rational> reference;

        for (std::size_t step = 0; step < total_vertices; ++step) {
            if (step > 0) {
                for (std::size_t axis = knots.size(); axis-- > 0;) {
                    if (++indices[axis] < knots[axis].size()) {
                        location[axis] = knots[axis][indices[axis]];
                        break;
                    }
                    indices[axis] = 0;
                    location[axis] = knots[axis][0];
                }
            }

            budget.visit(glyph.evaluation_work());
            const auto outline = glyph.at(location);
            budget.stats.left_segments = budget.validate_input(outline);
            if (!topology) {
                previous = detail::seam_previous(outline, contour, seam);
                topology = capture_topology(outline);
            } else {
                verify_topology(outline, *topology);
            }

            const auto &path = outline.contours[contour];
            const auto &a = path[previous];
            const auto &b = path[seam];
            const auto candidate = detail::join_seam(a, b, budget);
            // A constant pair imposes no constraint and replays at any
            // subsequent common cut, even if we see it before that cut.
            const bool valid = candidate && (!candidate->parameter ||
                detail::replay_seam(a, b, candidate->parent, *candidate->parameter, budget));
            budget.visit();
            if (!valid) {
                result.decision = JoinDecision::not_subdivision;
                result.witness = std::move(location);
                result.vertices = total_vertices;
                result.checked = step + 1;
                return result;
            }
            if (!candidate->parameter)
                continue;
            if (!cut) {
                cut = *candidate->parameter;
                reference = location;
            } else if (*cut != *candidate->parameter) {
                result.decision = JoinDecision::parameter_mismatch;
                result.witness = std::move(location);
                result.reference = std::move(reference);
                result.vertices = total_vertices;
                result.checked = step + 1;
                return result;
            }
        }

        if (!cut)
            cut = budget.bounded(Rational(1, 2));
        budget.visit();
        result.decision = JoinDecision::mergeable;
        result.parameter = std::move(cut);
        result.vertices = total_vertices;
        result.checked = total_vertices;
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}

} // namespace glyphometry
