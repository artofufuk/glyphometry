#include "advance_fit.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace glyphometry::sfnt {

AdvanceSweep::AdvanceSweep(const AxisSpace &space, const AdvanceFitOptions &options,
                           const detail::ComparisonBudget &budget)
    : space_(space), options_(options), budget_(budget) {
    const auto &axes = space.axes();
    if (!space.independent())
        throw Unsupported("User ranges need axes without cross-axis avar adjustments");
    const auto found = std::find_if(axes.begin(), axes.end(), [&](const auto &a) { return a.tag == options.axis; });
    if (found == axes.end() || options.fixed.contains(options.axis) || options.fixed.size() >= axes.size())
        throw std::invalid_argument("Expected a varying axis distinct from the fixed axes");
    const auto check = [&](const Rational &x) {
        const auto bits = detail::bit_size(x);
        budget.stats.max_input_bits = std::max(budget.stats.max_input_bits, bits);
        if (bits > budget.limits.max_coordinate_bits)
            throw StopReason::coordinate_bits;
    };
    check(options.range.lower);
    check(options.range.upper);
    check(options.target.lower);
    check(options.target.upper);
    for (const auto &item : options.fixed)
        check(item.second);
    const auto &[first, last] = options.range;
    if (first < found->minimum || first > last || last > found->maximum || options.target.lower > options.target.upper)
        throw std::invalid_argument("Invalid user range or advance target");
    axis_ = static_cast<std::size_t>(found - axes.begin());
    location_ = space.normalize_tags(options.fixed);
    lo_ = space.normalize_tags({{options.axis, first}})[axis_];
    hi_ = space.normalize_tags({{options.axis, last}})[axis_];
    slopes_[lo_] = 0;
    slopes_[hi_] = 0;
}

void AdvanceSweep::baseline(const Rational &value) {
    initial_ = budget_.bounded(initial_ + value);
}

// Add only slope changes. An entire run needs one ordered sweep, even
// when its glyphs have unrelated region supports.
void AdvanceSweep::ramp(const Rational &a, const Rational &b, const Rational &rise) {
    const auto &first = std::max(a, lo_);
    const auto &last = std::min(b, hi_);
    if (first >= last)
        return;
    const auto slope = budget_.bounded(rise / (b - a));
    auto &enter = slopes_[first];
    auto &leave = slopes_[last];
    enter = budget_.bounded(enter + slope);
    leave = budget_.bounded(leave - slope);
}

void AdvanceSweep::delta(std::span<const TupleAxis> support, const Rational &value) {
    budget_.visit();
    if (value == 0)
        return;
    budget_.visit(support.size());
    location_[axis_] = lo_;
    baseline(value * tuple_scalar(support, location_));
    const auto &a = support[axis_];
    if (lo_ == hi_ || a.inactive() || hi_ < a.start || a.end < lo_)
        return;
    location_[axis_] = a.peak;
    const auto height = budget_.bounded(value * tuple_scalar(support, location_));
    if (height == 0)
        return;
    if ((a.start == a.peak && lo_ < a.peak && a.peak <= hi_) ||
        (a.end == a.peak && lo_ <= a.peak && a.peak < hi_))
        throw Unsupported("Discontinuous advance support on the requested range");
    ramp(a.start, a.peak, height);
    ramp(a.peak, a.end, -height);
}

void AdvanceSweep::clip(const AdvanceKnot &a, const AdvanceKnot &b, AdvanceFit &result) const {
    const auto &[low, high] = options_.target;
    if (std::max(a.advance, b.advance) < low || std::min(a.advance, b.advance) > high)
        return;
    Rational left = a.normalized, right = b.normalized;
    if (a.advance != b.advance) {
        const auto inverse = [&](const Rational &width) {
            return budget_.bounded(a.normalized + (width - a.advance) * (b.normalized - a.normalized) /
                                                     (b.advance - a.advance));
        };
        const auto x = inverse(low), y = inverse(high);
        left = std::max(left, std::min(x, y));
        right = std::min(right, std::max(x, y));
    }
    const auto start = space_.preimage(axis_, left);
    const auto end = space_.preimage(axis_, right);
    MeasureInterval range{std::max(start.lower, options_.range.lower), std::min(end.upper, options_.range.upper)};
    auto &intervals = result.solutions;
    if (!intervals.empty() && intervals.back().upper >= range.lower)
        intervals.back().upper = std::max(intervals.back().upper, range.upper);
    else
        intervals.push_back(std::move(range));
}

AdvanceFit AdvanceSweep::solve() const {
    AdvanceFit result;
    result.extent = {initial_, initial_};
    Rational last = lo_, slope = 0, width = initial_;
    for (const auto &[x, change] : slopes_) {
        budget_.visit();
        if (change == 0 && x != lo_ && x != hi_)
            continue;
        if (result.profile.size() >= budget_.limits.max_certificate_pieces)
            throw StopReason::certificate_limit;
        width = budget_.bounded(width + (x - last) * slope);
        slope = budget_.bounded(slope + change);
        last = x;
        result.extent.lower = std::min(result.extent.lower, width);
        result.extent.upper = std::max(result.extent.upper, width);
        const AdvanceKnot knot{x, width};
        if (!result.profile.empty() || lo_ == hi_)
            clip(result.profile.empty() ? knot : result.profile.back(), knot, result);
        result.profile.push_back(knot);
    }
    return result;
}

} // namespace glyphometry::sfnt
