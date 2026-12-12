#include <glyphometry/section.hpp>
#include "bezier_split.hpp"
#include "comparison_budget.hpp"
#include "winding.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {

using detail::ComparisonBudget;
using Bands = std::vector<MeasureInterval>;

struct Probe {
    const Point &origin, &direction;
    Rational norm2, resolution;
    const ComparisonBudget &cost;
    Bands bands{};

    // Projection is affine. The first coordinate is s and the sign of
    // the second determines which side of the probe contains the point.
    Point project(const Point &p) const {
        const Rational x = p.x - origin.x, y = p.y - origin.y;
        return {cost.bounded((direction.x * x + direction.y * y) / norm2),
                cost.bounded(direction.x * y - direction.y * x)};
    }

    void isolate(const Segment &s, unsigned depth) {
        cost.visit();
        const auto &a = s.front(), &b = s.back();
        bool above = false, below = false;
        Rational lo = a.x, hi = a.x;
        for (const auto &p : s) {
            above |= p.y > 0;
            below |= p.y < 0;
            lo = std::min(lo, p.x);
            hi = std::max(hi, p.x);
        }
        if (!above || !below) {
            // Bernstein weights are strictly positive in the interior.
            if (!above && !below && lo != hi)
                throw SectionStatus::coincident;
            if (a.y == 0)
                bands.push_back({a.x, a.x});
            if (b.y == 0 && (a.y != 0 || b.x != a.x))
                bands.push_back({b.x, b.x});
            return;
        }
        if (s.size() == 2) {
            const Rational x = cost.bounded((a.x * b.y - b.x * a.y) / (b.y - a.y));
            bands.push_back({x, x});
            return;
        }
        if (hi - lo <= resolution) {
            bands.push_back({lo, hi});
            return;
        }
        if (depth == 0)
            throw SectionStatus::limit;
        const auto [first, second] = detail::halves(s);
        isolate(first, depth - 1);
        isolate(second, depth - 1);
    }

    void collect(const Outline &o) {
        Segment projected;
        projected.reserve(4);
        for (const auto &c : o.contours)
            for (const auto &s : c) {
                projected.clear();
                for (const auto &p : s)
                    projected.push_back(project(p));
                isolate(projected, 64);
            }
    }
};

Bands merge(Bands bands) {
    std::sort(bands.begin(), bands.end(), [](const auto &a, const auto &b) { return a.lower < b.lower; });
    Bands merged;
    for (auto &band : bands) {
        if (merged.empty() || merged.back().upper < band.lower)
            merged.push_back(std::move(band));
        else
            merged.back().upper = std::max(merged.back().upper, band.upper);
    }
    return merged;
}

int winding(const Outline &o, const Point &point, const ComparisonBudget &cost) {
    std::int64_t total = 0;
    for (const auto &c : o.contours)
        for (const auto &s : c) {
            cost.visit();
            const auto w = detail::ray_winding(s, point);
            if (!w)
                throw std::logic_error("Section failed to enclose a crossing");
            total += *w;
        }
    if (!std::in_range<int>(total))
        throw SectionStatus::limit;
    return static_cast<int>(total);
}

Section measure(const Outline &a, const Outline &b, Probe &probe, const Rational &tolerance) {
    const auto &cost = probe.cost;
    probe.collect(a);
    probe.collect(b);
    Section result;
    result.bands = merge(std::move(probe.bands));
    for (const auto &band : result.bands)
        result.uncertainty = cost.bounded(result.uncertainty + (band.upper - band.lower));
    if (result.uncertainty > tolerance)
        throw SectionStatus::limit;

    for (std::size_t i = 1; i < result.bands.size(); ++i) {
        const auto &lo = result.bands[i - 1].upper;
        const auto &hi = result.bands[i].lower;
        const Rational mid = cost.bounded((lo + hi) / 2);
        const Point q{cost.bounded(probe.origin.x + mid * probe.direction.x),
                      cost.bounded(probe.origin.y + mid * probe.direction.y)};
        const int wa = winding(a, q, cost), wb = winding(b, q, cost);
        result.runs.push_back({lo, hi, wa, wb});
        const bool left = wa != 0, right = wb != 0;
        const std::array active{left,           right,          left || right, left && right,
                                !left && right, left && !right, left != right};
        for (std::size_t j = 0; j < active.size(); ++j)
            if (active[j]) {
                auto &length = result.lengths[j];
                length.lower = cost.bounded(length.lower + (hi - lo));
            }
    }
    // Charge the union of all uncertain bands once, regardless of how
    // many coincident, tangent or closely spaced crossings occur inside.
    for (auto &length : result.lengths)
        length.upper = cost.bounded(length.lower + result.uncertainty);
    return result;
}

} // namespace

SectionResult compare_section(const Outline &a, const Outline &b, const Point &origin, const Point &direction,
                              const Rational &tolerance, const ComparisonLimits &limits, std::stop_token stop) {
    SectionResult result;
    detail::ComparisonBudget cost{limits, stop, result.stats};
    try {
        cost.visit();
        if (tolerance <= 0 || direction == Point{})
            return result;
        if (a.frame != b.frame || a.units_per_em != b.units_per_em)
            throw SectionStatus::incompatible_frame;
        result.stats.left_segments = cost.validate_input(a);
        result.stats.right_segments = cost.validate_input(b);
        for (const auto *v : {&origin.x, &origin.y, &direction.x, &direction.y, &tolerance})
            if (detail::bit_size(*v) > limits.max_coordinate_bits)
                throw SectionStatus::limit;
        const auto count = result.stats.left_segments + result.stats.right_segments;
        const Rational norm2 = cost.bounded(direction.x * direction.x + direction.y * direction.y);
        // At most three sign variations per cubic. The final union width
        // is checked independently before returning any measurement.
        Probe probe{origin, direction, norm2, cost.bounded(tolerance / (1 + 3 * count)), cost};
        auto section = measure(a, b, probe, tolerance);
        cost.visit(0);
        result.section.emplace(std::move(section));
        result.status = SectionStatus::bounded;
    } catch (SectionStatus status) {
        result.status = status;
    } catch (StopReason reason) {
        if (reason == StopReason::cancelled)
            result.status = SectionStatus::cancelled;
        else if (reason != StopReason::invalid_outline)
            result.status = SectionStatus::limit;
    }
    return result;
}

} // namespace glyphometry
