#pragma once

#include <glyphometry/deviation.hpp>
#include "comparison_limits.hpp"

namespace glyphometry::detail {

// Vector-valued difference of two corresponding segments.
struct CurveDeviation {
    MeasureInterval squared;
    MeasureInterval parameter;
    DeviationRelation relation{};
};

CurveDeviation curve_deviation(const Segment &difference, const Rational &threshold_squared,
                               unsigned bits, const ComparisonBudget &budget);

} // namespace glyphometry::detail
