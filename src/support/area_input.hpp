#pragma once

#include <glyphometry/area.hpp>
#include "comparison_limits.hpp"

namespace glyphometry::detail {

inline void validate_design_cell(AreaCell cell, const ComparisonBudget &budget) {
    const auto &base = cell.p00;
    budget.stats.left_segments = budget.validate_input(base);
    for (const Outline *other : {&cell.p10, &cell.p01, &cell.p11}) {
        budget.stats.right_segments = budget.validate_input(*other);
        if (base.units_per_em != other->units_per_em)
            throw StopReason::incompatible_units;
        if (base.frame != other->frame)
            throw StopReason::incompatible_frames;
        if (base.contours.size() != other->contours.size())
            throw StopReason::incompatible_masters;
        for (std::size_t i = 0; i < base.contours.size(); ++i) {
            const auto &a = base.contours[i], &b = other->contours[i];
            if (a.size() != b.size())
                throw StopReason::incompatible_masters;
            for (std::size_t j = 0; j < a.size(); ++j)
                if (a[j].size() != b[j].size())
                    throw StopReason::incompatible_masters;
        }
    }
}

inline void validate_area_cell(AreaCell cell, const ComparisonBudget &budget) {
    validate_design_cell(cell, budget);
    if (cell.p00.contours.size() > budget.limits.max_certificate_pieces)
        throw StopReason::certificate_limit;
}

} // namespace glyphometry::detail
