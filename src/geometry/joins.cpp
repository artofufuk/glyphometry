#include <glyphometry/joins.hpp>
#include "area_input.hpp"
#include "biquadratic.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {

using detail::ComparisonBudget;
using Vectors = std::array<Point, 4>;

Rational dot(const Point &a, const Point &b) { return a.x * b.x + a.y * b.y; }
Rational cross(const Point &a, const Point &b) { return a.x * b.y - a.y * b.x; }

struct Tangents {
    Vectors in, out;
};

Tangents handles(DesignCell cell, std::size_t contour, std::size_t node) {
    Tangents pair;
    std::size_t i = 0;
    for (const auto *master : {&cell.p00, &cell.p10, &cell.p01, &cell.p11}) {
        const auto &path = master->contours[contour];
        const auto &previous = path[node ? node - 1 : path.size() - 1];
        const auto &a = previous[previous.size() - 2], &p = path[node][0], &b = path[node][1];
        // The positive degree factors cancel from all angle comparisons.
        pair.in[i] = {p.x - a.x, p.y - a.y};
        pair.out[i] = {b.x - p.x, b.y - p.y};
        ++i;
    }
    return pair;
}

// Multiplication of two degree (1,1) patches. The low corner bit is u.
// Divide the sums by the corresponding degree-two binomial coefficients.
template <class Op>
AreaSurface product(const Vectors &a, const Vectors &b, Op op, const ComparisonBudget &budget) {
    AreaSurface result;
    auto &net = result.coefficients;
    for (std::size_t i = 0; i < 4; ++i)
        for (std::size_t j = 0; j < 4; ++j)
            net[i % 2 + j % 2][i / 2 + j / 2] += op(a[i], b[j]);
    for (std::size_t i = 0; i < 3; ++i)
        for (std::size_t j = 0; j < 3; ++j)
            net[i][j] = budget.bounded(net[i][j] / ((i == 1 ? 2 : 1) * (j == 1 ? 2 : 1)));
    return result;
}

struct Turn {
    AreaSurface dot, cross;
};

struct LimitCheck {
    std::optional<AreaSurface> violation;
    bool tight = false;
};

// Requires a positive dot product on the entire cell. A negative
// coefficient alone cannot prove a kink. Check the polynomial sign.
LimitCheck check_limit(const Turn &turn, const Rational &limit, const ComparisonBudget &budget) {
    bool tight = false;
    for (int side : {-1, 1}) {
        AreaSurface margin;
        for (std::size_t i = 0; i < 3; ++i)
            for (std::size_t j = 0; j < 3; ++j)
                margin.coefficients[i][j] = budget.bounded(limit * turn.dot.coefficients[i][j] +
                                                           side * turn.cross.coefficients[i][j]);
        const auto relation = margin.classify();
        if (relation == AreaRelation::below || relation == AreaRelation::touches_from_below ||
            relation == AreaRelation::crosses)
            return {std::move(margin), false};
        tight |= relation == AreaRelation::touches_from_above || relation == AreaRelation::equal;
    }
    return {std::nullopt, tight};
}

// A positive continuous denominator on a compact cell guarantees a
// finite upper bracket. The work and bit budgets also apply to doubling.
MeasureInterval peak(const Turn &turn, const JoinOptions &options, const ComparisonBudget &budget) {
    Rational lo = options.max_tangent;
    Rational hi = std::max(Rational(1), Rational(2 * lo));
    for (;;) {
        const auto result = check_limit(turn, hi, budget);
        if (result.tight)
            return {hi, hi};
        if (!result.violation)
            break;
        lo = hi;
        hi = budget.bounded(2 * hi);
    }
    for (unsigned i = 0; i < options.bits; ++i) {
        const Rational mid = budget.bounded((lo + hi) / 2);
        const auto result = check_limit(turn, mid, budget);
        if (result.tight)
            return {mid, mid};
        (result.violation ? lo : hi) = mid;
    }
    return {lo, hi};
}

// A squared length with nonzero corner values can only touch zero
// on an edge at a double root. For Bernstein controls a,b,c this
// requires b < 0 and ac = b^2. Its parameter a/(a-b) is rational.
AxisBox stationary_location(const AreaSurface &norm, unsigned bits, const ComparisonBudget &budget) {
    const auto &net = norm.coefficients;
    for (bool along_u : {true, false}) {
        for (std::size_t i : {0u, 2u}) {
            const auto &a = along_u ? net[0][i] : net[i][0];
            const auto &b = along_u ? net[1][i] : net[i][1];
            const auto &c = along_u ? net[2][i] : net[i][2];
            if (b < 0 && a * c == b * b) {
                const Rational t = budget.bounded(a / (a - b));
                const MeasureInterval edge{i / 2, i / 2}, root{t, t};
                return along_u ? AxisBox{root, edge} : AxisBox{edge, root};
            }
        }
    }
    budget.visit(2 * bits);
    return norm.locate(0, bits).location.value();
}

void record(JoinAudit &audit, JoinFinding finding, const ComparisonBudget &budget) {
    if (audit.findings.size() >= budget.limits.max_certificate_pieces)
        throw StopReason::certificate_limit;
    audit.findings.push_back(std::move(finding));
}

void check_node(DesignCell cell, std::size_t contour, std::size_t node, const JoinOptions &options,
                const ComparisonBudget &budget, JoinAudit &audit) {
    budget.visit();
    const auto [in, out] = handles(cell, contour, node);
    bool outside = false;
    for (std::size_t i = 0; i < 4; ++i) {
        if (in[i] == Point{} || out[i] == Point{}) {
            ++audit.stationary_corners;
            return;
        }
        const auto d = dot(in[i], out[i]);
        outside |= d <= 0 || abs(cross(in[i], out[i])) > options.max_tangent * d;
    }
    if (outside) {
        ++audit.outside_corners;
        return;
    }

    // At implied TrueType on-curve points the two handles coincide.
    // A common strict component sign excludes a stationary blend.
    if (in == out) {
        for (auto component : {&Point::x, &Point::y}) {
            const bool positive = in.front().*component > 0;
            if (std::all_of(in.begin(), in.end(), [&](const Point &p) {
                    return positive ? p.*component > 0 : p.*component < 0;
                })) {
                ++audit.within;
                return;
            }
        }
    }

    auto d = product(in, out, dot, budget);
    if (d.classify() != AreaRelation::above) {
        // Dot alone cannot distinguish a vanished derivative from a
        // right angle. A squared length reaches zero exactly at a stop.
        for (bool incoming : {true, false}) {
            const auto &vectors = incoming ? in : out;
            const auto norm = product(vectors, vectors, dot, budget);
            if (norm.classify() == AreaRelation::above)
                continue;
            const auto fault = incoming ? JoinFault::stationary_incoming : JoinFault::stationary_outgoing;
            record(audit, {contour, node, fault, stationary_location(norm, options.bits, budget), {}}, budget);
            return;
        }
        // The four corners have positive dot, so continuity guarantees
        // a right angle even when a larger turn occurs elsewhere.
        budget.visit(2 * options.bits);
        record(audit, {contour, node, JoinFault::nonacute, d.locate(0, options.bits).location.value(), {}}, budget);
        return;
    }

    const Turn turn{std::move(d), product(in, out, cross, budget)};
    auto margin = check_limit(turn, options.max_tangent, budget).violation;
    if (!margin) {
        ++audit.within;
        return;
    }
    const auto box = detail::negative_location(std::move(*margin), options.bits, budget);
    record(audit, {contour, node, JoinFault::kink, box, peak(turn, options, budget)}, budget);
}

} // namespace

JoinResult audit_joins(DesignCell cell, const JoinOptions &options, const ComparisonLimits &limits,
                       std::stop_token stop) {
    if (options.bits > 64 || options.max_tangent < 0)
        throw std::invalid_argument("Expected a nonnegative tangent limit and 0..64 refinement bits");
    JoinResult result;
    const detail::ComparisonBudget budget{limits, stop, result.stats};
    try {
        budget.visit();
        if (detail::bit_size(options.max_tangent) > limits.max_coordinate_bits)
            throw StopReason::coordinate_bits;
        detail::validate_design_cell(cell, budget);
        JoinAudit audit;
        for (std::size_t i = 0; i < cell.p00.contours.size(); ++i)
            for (std::size_t j = 0; j < cell.p00.contours[i].size(); ++j)
                check_node(cell, i, j, options, budget, audit);
        budget.visit();
        result.stats.certificate_pieces = audit.findings.size();
        result.audit = std::move(audit);
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}

} // namespace glyphometry
