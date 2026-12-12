#pragma once

#include "comparison_limits.hpp"
#include "gvar.hpp"
#include <glyphometry/variable.hpp>

namespace glyphometry::sfnt {

class AdvanceSweep {
public:
    AdvanceSweep(const AxisSpace &space, const AdvanceFitOptions &options, const detail::ComparisonBudget &budget);
    void baseline(const Rational &value);
    void delta(std::span<const TupleAxis> support, const Rational &value);
    [[nodiscard]] AdvanceFit solve() const;

private:
    const AxisSpace &space_;
    const AdvanceFitOptions &options_;
    const detail::ComparisonBudget &budget_;
    std::size_t axis_;
    std::vector<Rational> location_;
    Rational lo_, hi_, initial_;
    std::map<Rational, Rational> slopes_;

    void ramp(const Rational &a, const Rational &b, const Rational &rise);
    void clip(const AdvanceKnot &a, const AdvanceKnot &b, AdvanceFit &result) const;
};

} // namespace glyphometry::sfnt
