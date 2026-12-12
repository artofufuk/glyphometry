#include <glyphometry/area.hpp>
#include "area_input.hpp"
#include "area_integral.hpp"

#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {

AreaSurface integrate(AreaCell cell, std::size_t contour, const detail::ComparisonBudget &budget) {
    const std::array<const Contour *, 4> paths{&cell.p00.contours[contour], &cell.p10.contours[contour],
                                               &cell.p01.contours[contour], &cell.p11.contours[contour]};
    AreaSurface surface;
    auto &net = surface.coefficients;
    // The low and high bits index the two linear Bernstein bases.
    // Products sharing an index sum into the same quadratic coefficient.
    detail::for_area_pairs(*paths[0], [&](std::size_t s, std::size_t i, std::size_t j, unsigned weight) {
        for (std::size_t a = 0; a < paths.size(); ++a)
            for (std::size_t b = 0; b < paths.size(); ++b) {
                auto &entry = net[(a % 2) + (b % 2)][a / 2 + b / 2];
                const auto cross = detail::area_cross((*paths[a])[s][i], (*paths[b])[s][j]);
                entry = budget.bounded(entry + weight * cross);
            }
    });
    constexpr unsigned binomial[] = {1, 2, 1};
    for (std::size_t i = 0; i < 3; ++i)
        for (std::size_t j = 0; j < 3; ++j)
            net[i][j] = budget.bounded(net[i][j] / (detail::area_scale * binomial[i] * binomial[j]));
    return surface;
}

Rational quadratic(const std::array<Rational, 3> &row, const Rational &t) {
    const Rational s = 1 - t;
    return s * s * row[0] + 2 * s * t * row[1] + t * t * row[2];
}

} // namespace

Rational AreaSurface::at(const Rational &u, const Rational &v) const {
    if (u < 0 || u > 1 || v < 0 || v > 1)
        throw std::invalid_argument("Area coordinates must be in [0,1]");
    return quadratic({quadratic(coefficients[0], v), quadratic(coefficients[1], v),
                      quadratic(coefficients[2], v)}, u);
}

AreaResult area_model(AreaCell cell, const ComparisonLimits &limits, std::stop_token stop) {
    AreaResult result;
    detail::ComparisonBudget budget{limits, stop, result.stats};
    try {
        detail::validate_area_cell(cell, budget);
        AreaModel model;
        model.contours.reserve(cell.p00.contours.size());
        for (std::size_t k = 0; k < cell.p00.contours.size(); ++k) {
            const auto &surface = model.contours.emplace_back(integrate(cell, k, budget));
            for (std::size_t i = 0; i < 3; ++i)
                for (std::size_t j = 0; j < 3; ++j) {
                    auto &sum = model.total.coefficients[i][j];
                    sum = budget.bounded(sum + surface.coefficients[i][j]);
                }
        }
        result.stats.certificate_pieces = model.contours.size();
        result.model = std::move(model);
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}

} // namespace glyphometry
