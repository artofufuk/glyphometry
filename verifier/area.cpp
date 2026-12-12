#include <glyphometry/area_verifier.hpp>
#include "area_input.hpp"

namespace glyphometry::verification {
namespace {

using detail::ComparisonBudget;

// Quadratic Bernstein numerators at 0, 1/2, 1, each divided by four.
Rational sample(const AreaSurface &surface, unsigned u, unsigned v) {
    constexpr int weights[3][3] = {{4, 0, 0}, {1, 2, 1}, {0, 0, 4}};
    Rational result = 0;
    for (unsigned i = 0; i < 3; ++i)
        for (unsigned j = 0; j < 3; ++j)
            result += weights[u][i] * weights[v][j] * surface.coefficients[i][j];
    return result / 16;
}

Rational casteljau(std::array<Rational, 4> row, std::size_t n, unsigned t) {
    for (; n > 1; --n)
        for (std::size_t i = 1; i < n; ++i)
            row[i - 1] = ((4 - t) * row[i - 1] + t * row[i]) / 4;
    return row.front();
}

// On a closed contour the integral of x dy equals signed area.
// x(t)y'(t) has degree at most five, so Boole's rule is exact.
Rational integrate(AreaCell cell, std::size_t k, unsigned u, unsigned v, const ComparisonBudget &budget) {
    const auto &path = cell.p00.contours[k];
    const std::array<unsigned, 4> blend{(2 - u) * (2 - v), u * (2 - v), (2 - u) * v, u * v};
    constexpr int weights[] = {7, 32, 12, 32, 7};
    Rational sum = 0;
    for (std::size_t s = 0; s < path.size(); ++s) {
        const auto n = path[s].size();
        std::array<Rational, 4> x{}, y{}, dy{};
        std::size_t corner = 0;
        for (const Outline *source : {&cell.p00, &cell.p10, &cell.p01, &cell.p11}) {
            const unsigned w = blend[corner++];
            if (!w)
                continue;
            const auto &segment = source->contours[k][s];
            for (std::size_t i = 0; i < n; ++i) {
                x[i] += w * segment[i].x;
                y[i] += w * segment[i].y;
            }
        }
        for (std::size_t i = 0; i + 1 < n; ++i)
            dy[i] = (n - 1) * (y[i + 1] - y[i]);
        for (unsigned t = 0; t < 5; ++t) {
            const Rational value = casteljau(x, n, t) * casteljau(dy, n - 1, t);
            sum = budget.bounded(sum + weights[t] * value);
        }
    }
    // Boole weights sum to 90. Both inputs to the product were scaled by four.
    return budget.bounded(sum / (90 * 16));
}

void check_size(const AreaSurface &surface, const ComparisonBudget &budget) {
    for (const auto &row : surface.coefficients)
        for (const auto &entry : row)
            if (detail::bit_size(entry) > budget.limits.max_intermediate_bits)
                throw StopReason::intermediate_bits;
}

} // namespace

Verdict verify_area_model(AreaCell cell, const AreaModel &model, const ComparisonLimits &limits, std::stop_token stop) {
    WorkStats stats;
    const ComparisonBudget budget{limits, stop, stats};
    try {
        detail::validate_area_cell(cell, budget);
        if (cell.p00.contours.size() != model.contours.size())
            return {false, "wrong number of area surfaces"};
        check_size(model.total, budget);
        for (const auto &surface : model.contours)
            check_size(surface, budget);
        // Degree at most two in each axis makes this grid unisolvent.
        for (unsigned u = 0; u < 3; ++u)
            for (unsigned v = 0; v < 3; ++v) {
                Rational total = 0;
                for (std::size_t k = 0; k < model.contours.size(); ++k) {
                    const auto area = integrate(cell, k, u, v, budget);
                    if (sample(model.contours[k], u, v) != area)
                        return {false, "contour area polynomial mismatch"};
                    total = budget.bounded(total + area);
                }
                if (sample(model.total, u, v) != total)
                    return {false, "total area polynomial mismatch"};
            }
        return {true, {}};
    } catch (StopReason reason) {
        return {false, reason == StopReason::cancelled ? "cancelled" : "invalid area cell or verification limit"};
    }
}

} // namespace glyphometry::verification
