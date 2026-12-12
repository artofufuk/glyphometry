#pragma once

#include <glyphometry/sweep.hpp>
#include <glyphometry/verifier.hpp>
#include "comparison_limits.hpp"

#include <algorithm>
#include <queue>

namespace glyphometry::sweep_detail {

using detail::ComparisonBudget;
using Curves = std::array<Segment, 2>;

Point difference(const Point &p, const Point &q);
Point mix(const Point &p, const Point &q, const Rational &t);
Rational square(const Point &v);
Rational dot(const Point &p, const Point &q);
Point evaluate_local(Segment controls, const Rational &t);

struct Projection {
    SweepNode support;
    Point closest;
    Rational lower{};
    std::array<Rational, 2> parameters{};
};

Projection project(const Curves &a, const Curves &b, const ComparisonBudget &budget);

struct Quadratic {
    Rational c{}, b{}, a{};
    unsigned weight{};

    Rational minimum() const {
        if (b < 0 && 2 * a + b > 0)
            return (c - b * b / (4 * a)) / weight;
        return (a + b < 0 ? Rational(a + b + c) : c) / weight;
    }
};

std::vector<Quadratic> coefficient_net(const Curves &a, const Curves &b, const ComparisonBudget &budget);

struct Domain {
    Rational lo{}, hi{1};
    Rational at(const Rational &t) const { return lo + (hi - lo) * t; }
};

struct Cell {
    Curves a, b;
    SweepPosition left, right;
    std::array<Domain, 3> spans{};
    unsigned depth{};
    std::size_t tree{};
    Rational lower{};

    bool operator<(const Cell &other) const {
        if (lower != other.lower)
            return lower > other.lower;
        return tree > other.tree;
    }
};

Rational curve_variation(const Curves &curves);

// Both queries cover exactly the same ordered pairs. Store tree indices
// while refining in priority order, then emit one compact preorder forest.
class Forest {
    struct Branch {
        SweepNode node{};
        std::size_t children{};
    };
    std::vector<Branch> branches;
    void emit(std::size_t index, std::vector<SweepNode> &out) const;

  public:
    SweepNode &leaf(const Cell &cell) { return branches[cell.tree].node; }
    std::size_t size() const { return branches.size(); }
    Cell root(OutlineMotion a, OutlineMotion b, std::size_t i, std::size_t j, std::size_t k, std::size_t l);
    Cell split(Cell &low, unsigned axis);
    std::vector<SweepNode> partition(std::size_t roots) const;
};

void validate(OutlineMotion a, OutlineMotion b, ComparisonBudget &budget);

template <class Result, class Query>
Result run(OutlineMotion a, OutlineMotion b, const ComparisonLimits &limits, std::stop_token stop, Query &&query) {
    Result result;
    ComparisonBudget budget{limits, stop, result.stats};
    try {
        validate(a, b, budget);
        auto search = query(budget);
        for (std::size_t i = 0; i < a.start.contours.size(); ++i)
            for (std::size_t j = 0; j < a.start.contours[i].size(); ++j)
                for (std::size_t k = 0; k < b.start.contours.size(); ++k)
                    for (std::size_t l = 0; l < b.start.contours[k].size(); ++l)
                        search.visit(search.forest.root(a, b, i, j, k, l));
        auto proof = search.refine();
        const std::array inputs{&a.start, &a.end, &b.start, &b.end};
        for (std::size_t i = 0; i < inputs.size(); ++i)
            proof.hashes[i] = verification::canonical_outline_hash(*inputs[i]);
        budget.visit(0);
        result.target_met = search.met(proof);
        result.certificate = std::move(proof);
        result.status = SweepStatus::bounded;
    } catch (SweepStatus status) {
        result.status = status;
    } catch (StopReason reason) {
        result.status = reason == StopReason::cancelled         ? SweepStatus::cancelled
                        : reason == StopReason::invalid_outline ? SweepStatus::invalid_input
                                                                : SweepStatus::limit;
    }
    if (!result.certificate)
        result.stats.certificate_pieces = 0;
    return result;
}

} // namespace glyphometry::sweep_detail
