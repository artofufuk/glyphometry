#include <glyphometry/sweep_verifier.hpp>
#include "comparison_limits.hpp"

#include <algorithm>
#include <stdexcept>

namespace glyphometry::verification {
namespace {

using detail::ComparisonBudget;
using Ends = std::array<Segment, 2>;

void require(bool value, const char *message) {
    if (!value)
        throw std::invalid_argument(message);
}

Rational dot(const Point &a, const Point &b) {
    return a.x * b.x + a.y * b.y;
}

Point minus(const Point &a, const Point &b) {
    return {a.x - b.x, a.y - b.y};
}

constexpr unsigned choose[4][4]{{1}, {1, 1}, {1, 2, 1}, {1, 3, 3, 1}};

// The j-th control of the left half is the midpoint evaluation of
// the prefix of degree j. Reverse the indexing for the right half.
Ends restrict_half(const Ends &curves, bool right) {
    Ends restricted = curves;
    const auto degree = curves[0].size() - 1;
    for (unsigned k = 0; k < 2; ++k)
        for (std::size_t j = 1; j <= degree; ++j) {
            Point sum{};
            for (std::size_t i = 0; i <= j; ++i) {
                const auto &p = curves[k][right ? degree - i : i];
                sum.x += p.x * choose[j][i];
                sum.y += p.y * choose[j][i];
            }
            const unsigned denom = 1u << j;
            restricted[k][right ? degree - j : j] = {sum.x / denom, sum.y / denom};
        }
    return restricted;
}

Ends restrict_axis(const Ends &curves, bool right) {
    Ends restricted = curves;
    for (std::size_t i = 0; i < curves[0].size(); ++i)
        restricted[right ? 0 : 1][i] = {(curves[0][i].x + curves[1][i].x) / 2,
                                        (curves[0][i].y + curves[1][i].y) / 2};
    return restricted;
}

Point corner(const Ends &a, const Ends &b, unsigned id) {
    const unsigned k = id / 16, i = (id / 4) % 4, j = id % 4;
    require(k < 2 && i < a[k].size() && j < b[k].size(), "Invalid support index");
    return minus(a[k][i], b[k][j]);
}

Point normal(const Ends &a, const Ends &b, const SweepNode &node) {
    const Point p = corner(a, b, node.first), q = corner(a, b, node.second);
    const Point d = minus(q, p);
    const Rational norm = dot(d, d);
    Point w = p;
    if (norm != 0) {
        const Rational r = std::clamp<Rational>(-dot(p, d) / norm, 0, 1);
        w = {p.x + r * d.x, p.y + r * d.y};
    }
    return w;
}

// A support w proves ||D|| >= ||w|| when w.D >= w.w everywhere.
// The convex combination property reduces this to the two finite nets.
Rational support(const Ends &a, const Ends &b, const SweepNode &node, const ComparisonBudget &budget) {
    const auto w = normal(a, b, node);
    const Rational bound = budget.bounded(dot(w, w));
    require(bound > 0, "Degenerate support");
    for (unsigned k = 0; k < 2; ++k)
        for (const auto &left : a[k])
            for (const auto &right : b[k])
                require(budget.bounded(dot(w, minus(left, right))) >= bound, "Invalid support plane");
    return bound;
}

// Independent construction: elevate each position curve to twice its
// degree, and form its squared norm separately. This avoids constructing
// any coefficients from products of relative velocities.
struct Term {
    Point position;
    Rational square{};
};

std::vector<Term> elevate_norm(const Segment &s) {
    const auto n = s.size() - 1;
    std::vector<Term> terms(2 * n + 1);
    for (std::size_t k = 0; k <= 2 * n; ++k) {
        auto &term = terms[k];
        unsigned sum = 0;
        for (std::size_t i = k > n ? k - n : 0; i <= std::min(n, k); ++i) {
            const auto w = choose[n][i] * choose[n][k - i];
            term.position.x += w * s[i].x;
            term.position.y += w * s[i].y;
            term.square += w * dot(s[i], s[k - i]);
            sum += w;
        }
        term.position.x /= sum;
        term.position.y /= sum;
        term.square /= sum;
    }
    return terms;
}

Rational coefficient(const Term &a, const Term &b) {
    return a.square + b.square - 2 * dot(a.position, b.position);
}

Rational check_coefficients(const Ends &a, const Ends &b, const ComparisonBudget &budget,
                            const std::optional<Rational> &open_end = {}) {
    auto at_endpoints = [](const Ends &curves) {
        return std::array{elevate_norm(curves[0]), elevate_norm(restrict_axis(curves, false)[1]),
                          elevate_norm(curves[1])};
    };
    const auto p = at_endpoints(a), q = at_endpoints(b);
    std::optional<Rational> bound;
    for (std::size_t i = 0; i < p[0].size(); ++i)
        for (std::size_t j = 0; j < q[0].size(); ++j) {
            const auto left = coefficient(p[0][i], q[0][j]);
            const auto right = coefficient(p[2][i], q[2][j]);
            // Recover the middle Bernstein ordinate from the midpoint.
            const Rational mid = 2 * coefficient(p[1][i], q[1][j]) - (left + right) / 2;
            Rational value = std::min(left, right);
            if (mid < value)
                value = (left * right - mid * mid) / (left + right - 2 * mid);
            value = budget.bounded(value);
            if (open_end && value == *open_end)
                require(left > value && right == value, "Equality before the safe prefix ends");
            if (!bound || value < *bound)
                bound = std::move(value);
        }
    require(open_end ? *bound >= *open_end : *bound > 0, "Insufficient coefficient bound");
    return *bound;
}

Ends prefix(const Ends &net, const Rational &t) {
    Ends restricted = net;
    for (std::size_t i = 0; i < net[0].size(); ++i) {
        const Point &p = net[0][i], &q = net[1][i];
        restricted[1][i] = {(1 - t) * p.x + t * q.x, (1 - t) * p.y + t * q.y};
    }
    return restricted;
}

// Prove strict separation over [0,t), or [0,1] for a clear result.
// Restriction and sign checks avoid solving the producer's root equations.
void check_prefix(const Ends &a, const Ends &b, const SweepNode &node, const ComparisonBudget &budget,
                  const ContactCertificate &contact) {
    const auto &t = contact.safe_before;
    if (node.step == SweepStep::perpendicular)
        require(node.first < 2 && node.second < 2, "Invalid chord selector");
    if (t == 0) {
        if (node.step == SweepStep::support)
            (void)normal(a, b, node);
        return;
    }
    const bool closed = contact.decision == SweepDecision::clear;
    const auto r2 = budget.bounded(contact.clearance * contact.clearance);
    const auto left = prefix(a, t), right = prefix(b, t);
    if (node.step == SweepStep::bernstein) {
        if (closed)
            require(check_coefficients(left, right, budget) > r2, "Contact in a clear interval");
        else
            (void)check_coefficients(left, right, budget, r2);
        return;
    }
    Point w;
    if (node.step == SweepStep::perpendicular) {
        const auto &row = node.first == 0 ? a[0] : b[0];
        const auto edge = node.second == 0 ? minus(row.back(), row.front()) : minus(row.front(), row.back());
        w = {-edge.y, edge.x};
    } else {
        require(node.step == SweepStep::support, "Missing separation bound");
        w = normal(a, b, node);
    }
    const auto threshold = budget.bounded(dot(w, w) * r2);
    for (unsigned k = 0; k < 2; ++k)
        for (const auto &p : left[k])
            for (const auto &q : right[k]) {
                const auto projected = budget.bounded(dot(w, minus(p, q)));
                const auto square = budget.bounded(projected * projected);
                const bool strict = closed || k == 0;
                require(projected >= 0 && (strict ? square > threshold : square >= threshold),
                        "Invalid separating direction");
            }
}

struct Replay {
    const std::vector<SweepNode> &nodes;
    const ComparisonBudget &budget;
    const ContactCertificate *contact{};
    std::size_t cursor{};
    std::optional<Rational> minimum{};

    void visit(const Ends &a, const Ends &b, unsigned depth = 0) {
        budget.visit();
        require(cursor < nodes.size() && depth <= 96, "Truncated or overdeep partition");
        const auto &node = nodes[cursor++];
        if (node.step != SweepStep::support && node.step != SweepStep::perpendicular)
            require(!node.first && !node.second, "Unexpected support indices");
        switch (node.step) {
        case SweepStep::split_left:
            visit(restrict_half(a, false), b, depth + 1);
            visit(restrict_half(a, true), b, depth + 1);
            return;
        case SweepStep::split_right:
            visit(a, restrict_half(b, false), depth + 1);
            visit(a, restrict_half(b, true), depth + 1);
            return;
        case SweepStep::split_axis:
            require(!contact, "Unexpected time subdivision");
            visit(restrict_axis(a, false), restrict_axis(b, false), depth + 1);
            visit(restrict_axis(a, true), restrict_axis(b, true), depth + 1);
            return;
        case SweepStep::perpendicular:
            require(contact != nullptr, "Unexpected chord support");
            break;
        case SweepStep::zero:
        case SweepStep::bernstein:
        case SweepStep::support:
            break;
        default:
            throw std::invalid_argument("Invalid partition step");
        }
        require(++budget.stats.certificate_pieces <= budget.limits.max_certificate_pieces, "Too many leaves");
        if (contact) {
            check_prefix(a, b, node, budget, *contact);
            return;
        }
        Rational bound{};
        if (node.step == SweepStep::support)
            bound = support(a, b, node, budget);
        if (node.step == SweepStep::bernstein)
            bound = check_coefficients(a, b, budget);
        if (!minimum || bound < *minimum)
            minimum = bound;
    }
};

Point at(const OutlineMotion &motion, const SweepPosition &where, const Rational &axis,
         const ComparisonBudget &budget) {
    const auto &s = budget.bounded(where.parameter);
    require(s >= 0 && s <= 1, "Curve parameter outside the unit interval");
    const auto &a = motion.start.contours.at(where.contour).at(where.segment);
    const auto &b = motion.end.contours.at(where.contour).at(where.segment);
    Point value{};
    for (std::size_t i = 0; i < a.size(); ++i) {
        Rational weight = choose[a.size() - 1][i];
        for (std::size_t j = 1; j < a.size(); ++j)
            weight *= j <= i ? s : Rational(1 - s);
        value.x += weight * ((1 - axis) * a[i].x + axis * b[i].x);
        value.y += weight * ((1 - axis) * a[i].y + axis * b[i].y);
    }
    return value;
}

void validate_pair(const OutlineMotion &motion) {
    const auto &p = motion.start.contours, &q = motion.end.contours;
    require(p.size() == q.size(), "Master contour count mismatch");
    for (std::size_t i = 0; i < p.size(); ++i) {
        require(p[i].size() == q[i].size(), "Master segment count mismatch");
        for (std::size_t j = 0; j < p[i].size(); ++j)
            require(p[i][j].size() == q[i][j].size(), "Master degree mismatch");
    }
}

void validate_inputs(OutlineMotion a, OutlineMotion b, const std::array<std::string, 4> &hashes,
                     const ComparisonBudget &budget) {
    const std::array inputs{&a.start, &a.end, &b.start, &b.end};
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const auto &input = *inputs[i];
        require(budget.validate_input(input) > 0, "Empty outline");
        require(input.units_per_em == a.start.units_per_em && input.frame == a.start.frame, "Grid mismatch");
        require(canonical_outline_hash(input) == hashes[i], "Outline digest mismatch");
    }
    validate_pair(a);
    validate_pair(b);
}

Rational witness_distance(OutlineMotion a, OutlineMotion b, const SweepWitness &w,
                          const ComparisonBudget &budget) {
    const auto t = budget.bounded(w.axis);
    require(t >= 0 && t <= 1, "Axis outside the unit interval");
    const auto left = at(a, w.left, t, budget), right = at(b, w.right, t, budget);
    require(left == w.point_left && right == w.point_right, "Witness point mismatch");
    const auto delta = minus(left, right);

    return budget.bounded(dot(delta, delta));
}

void replay_partition(OutlineMotion a, OutlineMotion b, Replay &replay) {
    for (std::size_t i = 0; i < a.start.contours.size(); ++i)
        for (std::size_t j = 0; j < a.start.contours[i].size(); ++j) {
            const Ends first{a.start.contours[i][j], a.end.contours[i][j]};
            for (std::size_t k = 0; k < b.start.contours.size(); ++k)
                for (std::size_t l = 0; l < b.start.contours[k].size(); ++l)
                    replay.visit(first, {b.start.contours[k][l], b.end.contours[k][l]});
        }
    replay.budget.visit(0);
    require(replay.cursor == replay.nodes.size(), "Trailing partition nodes");
}

template <class Check> Verdict verify(const ComparisonLimits &limits, std::stop_token stop, Check check) {
    WorkStats stats{};
    ComparisonBudget budget{limits, stop, stats};
    try {
        return check(budget);
    } catch (StopReason reason) {
        return {false, reason == StopReason::cancelled ? "cancelled" : "invalid input or replay limit"};
    } catch (const std::exception &error) {
        return {false, error.what()};
    }
}
} // namespace

Verdict verify_sweep(OutlineMotion a, OutlineMotion b, const SweepCertificate &proof,
                     const ComparisonLimits &limits, std::stop_token stop) {
    return verify(limits, stop, [&](const ComparisonBudget &budget) -> Verdict {
        validate_inputs(a, b, proof.hashes, budget);
        require(witness_distance(a, b, proof.witness, budget) == proof.distance2.upper, "Wrong upper bound");
        Replay replay{proof.partition, budget};
        replay_partition(a, b, replay);
        require(replay.minimum && *replay.minimum == proof.distance2.lower &&
                    *replay.minimum <= proof.distance2.upper,
                "Wrong lower bound");
        return {true, "verified sweep"};
    });
}

Verdict verify_contact(OutlineMotion a, OutlineMotion b, const Rational &clearance,
                       const ContactCertificate &proof, const ComparisonLimits &limits, std::stop_token stop) {
    return verify(limits, stop, [&](const ComparisonBudget &budget) -> Verdict {
        validate_inputs(a, b, proof.hashes, budget);
        require(detail::bit_size(clearance) <= limits.max_coordinate_bits && clearance >= 0 &&
                    clearance == proof.clearance,
                "Unexpected clearance");
        const auto t = budget.bounded(proof.safe_before);
        require(t >= 0 && t <= 1, "Invalid prefix endpoint");
        if (proof.decision == SweepDecision::within) {
            require(proof.witness && proof.witness->axis >= t, "Missing or premature witness");
            require(witness_distance(a, b, *proof.witness, budget) <= clearance * clearance,
                    "Witness exceeds clearance");
        } else {
            require(!proof.witness && (proof.decision == SweepDecision::undecided ||
                                       (proof.decision == SweepDecision::clear && t == 1)),
                    "Inconsistent decision");
        }
        Replay replay{proof.partition, budget, &proof};
        replay_partition(a, b, replay);
        return {true, "verified first contact"};
    });
}

} // namespace glyphometry::verification
