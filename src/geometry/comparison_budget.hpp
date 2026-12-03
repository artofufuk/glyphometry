#pragma once

#include <glyphometry/representation.hpp>
#include <algorithm>

namespace glyphometry::detail {

inline std::size_t bit_size(const Rational& value) {
    auto n = numerator(value);
    if (n < 0) n = -n;
    const auto top = n == 0 ? 0 : boost::multiprecision::msb(n);
    return std::size_t(std::max(top, boost::multiprecision::msb(denominator(value)))) + 1;
}

struct ComparisonBudget {
    const ComparisonLimits& limits;
    std::stop_token stop;
    WorkStats& stats;
    using Clock = std::chrono::steady_clock;
    Clock::time_point started = limits.wall_time.count() > 0 ? Clock::now() : Clock::time_point{};

    void visit(std::size_t count = 1) const {
        if (stop.stop_requested()) throw StopReason::cancelled;
        if (limits.wall_time.count() > 0 &&
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started) >= limits.wall_time)
            throw StopReason::time_limit;
        if (count > limits.max_work - stats.work) throw StopReason::work_limit;
        stats.work += count;
    }
    Rational bounded(Rational value) const {
        visit();
        if (bit_size(value) > limits.max_intermediate_bits)
            throw StopReason::intermediate_bits;
        return value;
    }
    std::size_t validate_input(const Outline& input) const {
        visit();
        if (!input.units_per_em || input.frame.empty()) throw StopReason::invalid_outline;
        if (input.contours.size() > limits.max_contours) throw StopReason::contour_limit;
        std::size_t count = 0;
        for (const auto& contour : input.contours) {
            if (contour.empty()) throw StopReason::invalid_outline;
            if (contour.size() > limits.max_segments - count) throw StopReason::segment_limit;
            count += contour.size();
            const Point* last = nullptr;
            for (const auto& segment : contour) {
                visit();
                if (segment.size() < 2 || segment.size() > 4) throw StopReason::invalid_outline;
                for (const auto& p : segment) {
                    stats.max_input_bits = std::max({stats.max_input_bits, bit_size(p.x), bit_size(p.y)});
                    if (stats.max_input_bits > limits.max_coordinate_bits) throw StopReason::coordinate_bits;
                }
                if (last && *last != segment.front()) throw StopReason::invalid_outline;
                last = &segment.back();
            }
            if (*last != contour.front().front()) throw StopReason::invalid_outline;
        }
        return count;
    }
};

std::optional<RepresentationProof> find_representation(const Outline& a, const Outline& b,
                                                       ComparisonBudget& cost);
std::optional<Result> confirm_interior(const Outline& a, const Outline& b, const Point& point,
                                       const ComparisonBudget& cost);
void search_spatial(const Outline& a, const Outline& b, ComparisonBudget& cost, Result& result);

inline void record_stop(RepresentationResult& result, StopReason reason) {
    result.stop_reason = reason;
    if (reason == StopReason::invalid_outline)
        result.input_status = InputStatus::invalid;
    if (reason == StopReason::incompatible_frames || reason == StopReason::incompatible_units)
        result.input_status = InputStatus::unsupported;
}
} // namespace glyphometry::detail
