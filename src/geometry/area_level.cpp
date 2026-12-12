#include <glyphometry/area.hpp>
#include "biquadratic.hpp"
#include "polynomial.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {

using Row = std::array<Rational, 3>;
using Net = std::array<Row, 3>;
using detail::Polynomial;

int sign_of(const Rational &x) { return (x > 0) - (x < 0); }

// For nonnegative endpoints a,c the quadratic Bernstein form is
// nonnegative exactly when b >= 0 or a*c >= b*b.
int edge_min(const Row &row) {
    const auto &[a, b, c] = row;
    if (a < 0 || c < 0)
        return -1;
    if (b < 0)
        return sign_of(a * c - b * b);
    return a == 0 || c == 0 ? 0 : 1;
}

Row column(const Net &net, std::size_t j) {
    return {net[0][j], net[1][j], net[2][j]};
}

Polynomial power(const Row &b) {
    Polynomial p{b[0], 2 * (b[1] - b[0]), b[0] - 2 * b[1] + b[2]};
    detail::trim(p);
    return p;
}

// Minimum sign of D at stationary points with Q < 0, or +1 if none.
// The Sturm-Tarski query sums sign(F) at distinct open-interval roots
// of S = D'. The weight sign(Q)^2 - sign(Q) selects negative Q twice.
int stationary_sign(const Polynomial &d, const Polynomial &q) {
    const auto s = detail::derivative(d);
    if (s.size() == 1)
        return s.front() == 0 ? sign_of(d.front()) : 1;
    if (s.size() == 2) {
        const Rational root = -s[0] / s[1];
        if (root > 0 && root < 1 && detail::evaluate(q, root) < 0)
            return sign_of(detail::evaluate(d, root));
        return 1;
    }

    const auto slope = detail::derivative(s);
    auto weighted = detail::multiply(slope, q);
    const auto query = [&] {
        return detail::cauchy_index(detail::multiply(weighted, q), s) - detail::cauchy_index(weighted, s);
    };
    const int count = query();
    if (!count)
        return 1;
    weighted = detail::multiply(weighted, d);
    const int balance = query();
    if (balance == count)
        return 1;
    if (balance < 0)
        return -1;
    weighted = detail::multiply(weighted, d);
    const int nonzero = query();
    return nonzero > balance ? -1 : 0;
}

// With the boundary nonnegative, a negative interior value requires
// Q < 0 and D = P*R - Q^2 < 0, where P,Q,R are the columns in v.
// D is nonnegative at the ends of every Q < 0 component. A negative
// minimum or an isolated zero must therefore occur at a root of D'.
int minimum_sign(const Net &net) {
    const Row p = column(net, 0), r = column(net, 2);
    const int edge = std::min({edge_min(p), edge_min(r), edge_min(net.front()), edge_min(net.back())});
    if (edge < 0)
        return -1;
    const Row middle = column(net, 1);
    if (edge_min(middle) >= 0)
        return edge;
    const auto q = power(middle);
    const auto d = detail::subtract(detail::multiply(power(p), power(r)), detail::multiply(q, q));
    return std::min(edge, stationary_sign(d, q));
}

bool attained(AreaRelation relation) {
    return relation != AreaRelation::below && relation != AreaRelation::above;
}

Rational edge_minimum(const Row &row) {
    const auto &[a, b, c] = row;
    if (b >= a || b >= c)
        return std::min(a, c);
    return (a * c - b * b) / (a - 2 * b + c);
}

// The smallest coefficient is a lower bound and the boundary minimum
// is attained. Each sign query cuts the remaining *value* interval.
MeasureInterval minimum_range(const Net &net, unsigned bits) {
    Rational upper = std::min({edge_minimum(net.front()), edge_minimum(net.back()),
                               edge_minimum(column(net, 0)), edge_minimum(column(net, 2))});
    Rational lower = upper;
    for (const auto &row : net)
        lower = std::min(lower, *std::min_element(row.begin(), row.end()));
    if (lower == upper)
        return {upper, upper};
    const auto compare = [&](const Rational &value) {
        Net shifted = net;
        for (auto &row : shifted)
            for (auto &c : row)
                c -= value;
        return minimum_sign(shifted);
    };
    if (compare(upper) == 0)
        return {upper, upper};
    for (unsigned i = 0; i < bits; ++i) {
        const Rational mid = (lower + upper) / 2;
        const int sign = compare(mid);
        if (sign == 0)
            return {mid, mid};
        (sign < 0 ? upper : lower) = mid;
    }
    return {lower, upper};
}

// One de Casteljau split in a single axis. Both children include the seam.
std::pair<AreaSurface, AreaSurface> bisect(const AreaSurface &surface, bool along_u) {
    AreaSurface low, high;
    for (std::size_t i = 0; i < 3; ++i) {
        const Row row = along_u ? column(surface.coefficients, i) : surface.coefficients[i];
        const Rational a = (row[0] + row[1]) / 2, b = (row[1] + row[2]) / 2;
        const Rational mid = (a + b) / 2;
        const Row left{row[0], a, mid}, right{mid, b, row[2]};
        for (std::size_t j = 0; j < 3; ++j) {
            const auto u = along_u ? j : i, v = along_u ? i : j;
            low.coefficients[u][v] = left[j];
            high.coefficients[u][v] = right[j];
        }
    }
    return {std::move(low), std::move(high)};
}

} // namespace

AreaRelation AreaSurface::classify(const Rational &level) const {
    bool positive = false, negative = false, corner_equal = false;
    for (std::size_t i = 0; i < 3; ++i)
        for (std::size_t j = 0; j < 3; ++j) {
            const auto &c = coefficients[i][j];
            positive |= c > level;
            negative |= c < level;
            corner_equal |= i != 1 && j != 1 && c == level;
        }
    // All weights are positive in the open cell. A one-sided net can
    // attain its bound only at a corner or along an entire edge.
    if (!positive && !negative)
        return AreaRelation::equal;
    if (!negative)
        return corner_equal ? AreaRelation::touches_from_above : AreaRelation::above;
    if (!positive)
        return corner_equal ? AreaRelation::touches_from_below : AreaRelation::below;

    Net net = coefficients;
    for (auto &row : net)
        for (auto &entry : row)
            entry -= level;
    const int lo = minimum_sign(net);
    if (lo >= 0)
        return lo == 0 ? AreaRelation::touches_from_above : AreaRelation::above;
    for (auto &row : net)
        for (auto &entry : row)
            entry = -entry;
    const int neg_hi = minimum_sign(net);
    if (neg_hi >= 0)
        return neg_hi == 0 ? AreaRelation::touches_from_below : AreaRelation::below;
    return AreaRelation::crosses;
}

AreaExtrema AreaSurface::extrema(unsigned bits) const {
    if (bits > 64)
        throw std::invalid_argument("Area extrema accept at most 64 refinement bits");
    Net negative = coefficients;
    for (auto &row : negative)
        for (auto &c : row)
            c = -c;
    const auto opposite = minimum_range(negative, bits);
    return {minimum_range(coefficients, bits), {-opposite.upper, -opposite.lower}};
}

AreaLocation detail::negative_location(AreaSurface surface, unsigned bits, const ComparisonBudget &budget) {
    AreaLocation box{{0, 1}, {0, 1}};
    const Rational half(1, 2);
    for (unsigned i = 0; i < bits; ++i) {
        budget.visit();
        const Rational u = (box.u.lower + box.u.upper) / 2, v = (box.v.lower + box.v.upper) / 2;
        if (surface.at(half, half) < 0)
            return {{u, u}, {v, v}};
        for (bool along_u : {true, false}) {
            auto [low, high] = bisect(surface, along_u);
            auto &range = along_u ? box.u : box.v;
            const Rational &mid = along_u ? u : v;
            if (minimum_sign(low.coefficients) < 0) {
                surface = std::move(low);
                range.upper = mid;
            } else {
                surface = std::move(high);
                range.lower = mid;
            }
            // A strict violation on a newly exposed edge may give an
            // exact witness even when the midpoint satisfies the limit.
            for (std::size_t j : {0u, 2u})
                for (std::size_t k : {0u, 2u})
                    if (surface.coefficients[j][k] < 0) {
                        const auto &x = j ? box.u.upper : box.u.lower;
                        const auto &y = k ? box.v.upper : box.v.lower;
                        return {{x, x}, {y, y}};
                    }
        }
    }
    return box;
}

AreaLevel AreaSurface::locate(const Rational &level, unsigned bits) const {
    if (bits > 64)
        throw std::invalid_argument("Area location accepts at most 64 bits per axis");
    const auto relation = classify(level);
    if (!attained(relation))
        return {relation, std::nullopt};
    AreaLocation box{{0, 1}, {0, 1}};
    AreaSurface current = *this;
    for (unsigned i = 0; i < bits; ++i) {
        for (bool along_u : {true, false}) {
            auto [low, high] = bisect(current, along_u);
            auto &range = along_u ? box.u : box.v;
            const Rational mid = (range.lower + range.upper) / 2;
            if (attained(low.classify(level))) {
                current = std::move(low);
                range.upper = mid;
            } else {
                current = std::move(high);
                range.lower = mid;
            }
        }
    }
    return {relation, box};
}

} // namespace glyphometry
