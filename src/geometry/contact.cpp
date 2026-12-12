#include "sweep_internal.hpp"

namespace glyphometry {
namespace {
using namespace sweep_detail;

// First t in [0,1] with a*t^2 + b*t + c <= 0. A double root is a hit.
// Keep a rational root exactly. Otherwise retain a strictly positive
// lower evaluation and a nonpositive upper evaluation.
std::optional<MeasureInterval> crossing(const Quadratic &q, const Rational &tolerance,
                                        const ComparisonBudget &budget) {
    if (q.c <= 0)
        return MeasureInterval{};
    auto value = [&](const Rational &t) { return budget.bounded((q.a * t + q.b) * t + q.c); };
    Rational hi = 1;
    if (q.a > 0 && q.b < 0 && -q.b < 2 * q.a)
        hi = budget.bounded(-q.b / (2 * q.a));
    if (value(hi) > 0)
        return std::nullopt;
    const auto discriminant = budget.bounded(q.b * q.b - 4 * q.a * q.c);
    const auto n = numerator(discriminant), d = denominator(discriminant);
    const boost::multiprecision::cpp_int top = sqrt(n), bottom = sqrt(d);
    if (top * top == n && bottom * bottom == d) {
        // This form also covers a linear crossing.
        const auto root = budget.bounded(2 * q.c / (Rational(top, bottom) - q.b));
        return MeasureInterval{root, root};
    }
    Rational lo{};
    for (unsigned i = 0; i < 128 && 4 * (hi - lo) > tolerance; ++i) {
        const Rational mid = (lo + hi) / 2;
        if (value(mid) > 0)
            lo = mid;
        else
            hi = mid;
    }
    return MeasureInterval{lo, hi};
}

Projection at_axis(const Cell &cell, const Rational &axis, const ComparisonBudget &budget) {
    auto instance = [&](const Curves &curves) {
        auto row = curves[0];
        for (std::size_t i = 0; i < row.size(); ++i)
            row[i] = mix(row[i], curves[1][i], axis);
        return Curves{row, row};
    };
    return project(instance(cell.a), instance(cell.b), budget);
}

class ContactSearch {
    const ContactOptions &options;
    ComparisonBudget &budget;
    Rational radius2;
    ContactCertificate proof;
    std::priority_queue<Cell> pending;
    std::optional<Rational> frozen;

    // For fixed curve parameters the relative trajectory is a line.
    // Its first entry into the clearance disk is an attained upper bound.
    void consider(const Cell &cell, const std::array<Rational, 2> &uv) {
        if (proof.witness && proof.witness->axis <= cell.lower)
            return;
        std::array<Point, 2> a, b;
        for (unsigned k = 0; k < 2; ++k) {
            a[k] = evaluate_local(cell.a[k], uv[0]);
            b[k] = evaluate_local(cell.b[k], uv[1]);
        }
        const auto start = difference(a[0], b[0]);
        const auto delta = difference(difference(a[1], b[1]), start);
        const Quadratic q{budget.bounded(square(start) - radius2), budget.bounded(2 * dot(start, delta)),
                          budget.bounded(square(delta)), 1};
        const auto hit = crossing(q, options.axis_tolerance, budget);
        if (!hit || (proof.witness && hit->upper >= proof.witness->axis))
            return;
        const auto &t = hit->upper;
        SweepWitness w{cell.left, cell.right, t, mix(a[0], a[1], t), mix(b[0], b[1], t)};
        w.left.parameter = budget.bounded(cell.spans[0].at(uv[0]));
        w.right.parameter = budget.bounded(cell.spans[1].at(uv[1]));
        proof.witness = std::move(w);
    }

    // The minimum dot product at each endpoint interpolates to a lower
    // bound on all projected distances. Before this bound reaches the
    // threshold, the entire cell is strictly separated.
    bool support_prefix(Cell &cell, const Point &direction, SweepNode node) {
        const auto norm = budget.bounded(square(direction));
        if (norm == 0)
            return false;
        std::array<Rational, 2> lower{};
        for (unsigned k = 0; k < 2; ++k) {
            lower[k] = dot(direction, difference(cell.a[k].front(), cell.b[k].front()));
            for (const auto &p : cell.a[k])
                for (const auto &q : cell.b[k])
                    lower[k] = std::min(lower[k], budget.bounded(dot(direction, difference(p, q))));
        }
        const auto &s = lower[0];
        if (s <= 0 || s * s <= radius2 * norm)
            return false;
        const Rational v = lower[1] - s;
        const Quadratic q{budget.bounded(s * s - radius2 * norm), budget.bounded(2 * s * v), budget.bounded(v * v),
                          1};
        const auto hit = crossing(q, options.axis_tolerance, budget);
        if (!hit || hit->lower > cell.lower) {
            forest.leaf(cell) = node;
            if (!hit)
                return true;
            cell.lower = hit->lower;
        }
        return false;
    }

    // A sliding pair of line segments can enter the clearance disk
    // through an edge after its closest features have changed. Include
    // both edge normals even when the initial closest pair is a corner.
    bool chord_prefix(Cell &cell, unsigned side) {
        const auto &row = side ? cell.b[0] : cell.a[0];
        const auto chord = difference(row.back(), row.front());
        Point w{-chord.y, chord.x};
        const bool flip = dot(w, difference(cell.a[0].front(), cell.b[0].front())) < 0;
        if (flip)
            w = {-w.x, -w.y};
        return support_prefix(
            cell, w, {SweepStep::perpendicular, static_cast<std::uint8_t>(side), static_cast<std::uint8_t>(flip)});
    }

    // A weighted average can reach the threshold only if some coefficient
    // does. The coefficients retain the complete, unsampled time variable.
    bool coefficient_prefix(Cell &cell) {
        std::optional<Rational> earliest;
        for (auto q : coefficient_net(cell.a, cell.b, budget)) {
            q.c = budget.bounded(q.c - radius2 * q.weight);
            const auto hit = crossing(q, options.axis_tolerance, budget);
            if (hit && (!earliest || hit->lower < *earliest))
                earliest = hit->lower;
            if (earliest && *earliest <= cell.lower)
                break;
        }
        if (!earliest || *earliest > cell.lower || forest.leaf(cell).step == SweepStep::zero) {
            forest.leaf(cell) = {SweepStep::bernstein};
            if (!earliest)
                return true;
            cell.lower = *earliest;
        }
        return false;
    }

    void freeze(const Rational &t) {
        if (!frozen || t < *frozen)
            frozen = t;
    }

  public:
    Forest forest;

    ContactSearch(const Rational &clearance, const ContactOptions &opts, ComparisonBudget &cost)
        : options(opts), budget(cost), radius2(cost.bounded(clearance * clearance)) {
        proof.clearance = clearance;
    }

    bool met(const ContactCertificate &c) const {
        return c.decision == SweepDecision::clear ||
               (c.witness && c.witness->axis - c.safe_before <= options.axis_tolerance);
    }

    void visit(Cell cell) {
        budget.visit();
        cell.lower = 0;
        if (proof.witness && proof.witness->axis == 0) {
            freeze(0);
            return;
        }
        const auto full = project(cell.a, cell.b, budget);
        if (full.lower > radius2) {
            forest.leaf(cell) = full.support;
            return;
        }

        const auto initial = at_axis(cell, 0, budget);
        if (support_prefix(cell, initial.closest, initial.support) || chord_prefix(cell, 0) ||
            chord_prefix(cell, 1) || coefficient_prefix(cell))
            return;

        consider(cell, initial.parameters);
        consider(cell, full.parameters);
        if (cell.lower != 0 && (!proof.witness || cell.lower < proof.witness->axis))
            consider(cell, at_axis(cell, cell.lower, budget).parameters);
        consider(cell, {Rational(1, 2), Rational(1, 2)});

        if (cell.depth == options.max_depth || (proof.witness && cell.lower >= proof.witness->axis))
            freeze(cell.lower);
        else
            pending.push(std::move(cell));
    }

    ContactCertificate refine() {
        const auto roots = forest.size();
        auto &leaves = budget.stats.certificate_pieces;
        leaves = roots;
        for (;;) {
            budget.visit();
            if (!frozen && pending.empty()) {
                proof.safe_before = 1;
                proof.decision = SweepDecision::clear;
                break;
            }
            const bool blocked = pending.empty() || (frozen && *frozen <= pending.top().lower);
            proof.safe_before = blocked ? *frozen : pending.top().lower;
            proof.decision = proof.witness ? SweepDecision::within : SweepDecision::undecided;
            if (pending.empty() || (blocked && proof.witness) || met(proof) ||
                leaves >= budget.limits.max_certificate_pieces)
                break;
            Cell low = pending.top();
            pending.pop();
            const auto left = curve_variation(low.a), right = curve_variation(low.b);
            if (left == 0 && right == 0) {
                freeze(low.lower);
                continue;
            }
            auto high = forest.split(low, left >= right ? 0 : 1);
            visit(std::move(low));
            visit(std::move(high));
            ++leaves;
        }
        proof.partition = forest.partition(roots);
        return std::move(proof);
    }
};

} // namespace

ContactResult first_contact(OutlineMotion a, OutlineMotion b, const Rational &clearance,
                            const ContactOptions &options, const ComparisonLimits &limits, std::stop_token stop) {
    if (clearance < 0 || options.axis_tolerance < 0 || options.axis_tolerance > 1 || options.max_depth > 96)
        return {};
    return sweep_detail::run<ContactResult>(a, b, limits, stop, [&](detail::ComparisonBudget &budget) {
        if (detail::bit_size(clearance) > limits.max_coordinate_bits ||
            detail::bit_size(options.axis_tolerance) > limits.max_coordinate_bits)
            throw SweepStatus::limit;
        return ContactSearch(clearance, options, budget);
    });
}

} // namespace glyphometry
