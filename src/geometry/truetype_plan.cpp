#include <glyphometry/truetype_plan.hpp>

#include "comparison_limits.hpp"
#include "polynomial.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>

namespace glyphometry {
namespace {
using detail::ComparisonBudget;
using detail::Polynomial;
using Edges = std::array<std::array<bool, 2>, 2>;

Rational snap(const Rational &x) {
    // Integer division truncates towards zero. Take the floor of x + 1/2.
    const auto d = denominator(x);
    const boost::multiprecision::cpp_int n = 2 * numerator(x) + d;
    return n < 0 ? Rational(-((-n + 2 * d - 1) / (2 * d))) : Rational(n / (2 * d));
}

Point snap(const Point &p) { return {snap(p.x), snap(p.y)}; }

Point middle(const Point &a, const Point &b) { return {(a.x + b.x) / 2, (a.y + b.y) / 2}; }

// The endpoints were checked separately. At the distinct open roots
// of s = f', sum(sign(f)^2 - sign(f)). Each negative minimum adds two,
// while a tangency at the allowed error contributes zero.
bool nonnegative(const Polynomial &f, const ComparisonBudget &cost) {
    if (f.size() <= 2)
        return true;
    if (detail::evaluate(f, Rational(1, 2)) < 0)
        return false;
    const auto hull = detail::bernstein(f);
    if (std::all_of(hull.begin(), hull.end(), [](const auto &v) { return v >= 0; }))
        return true;
    const auto s = detail::derivative(f);
    const auto query = detail::multiply(detail::derivative(s), f);
    const auto squared = detail::multiply(query, f);
    for (const auto &v : squared)
        cost.bounded(v);
    return detail::cauchy_index(query, s) == detail::cauchy_index(squared, s);
}

bool fits(const Segment &source, const Segment &rounded, const Rational &limit2,
          const ComparisonBudget &cost) {
    cost.visit();
    auto difference = source;
    bool inside = true;
    for (std::size_t i = 0; i < source.size(); ++i) {
        auto &p = difference[i];
        p.x -= rounded[i].x;
        p.y -= rounded[i].y;
        if (cost.bounded(p.x * p.x + p.y * p.y) > limit2) {
            if (!i || i + 1 == source.size())
                return false;
            inside = false;
        }
    }
    // The Euclidean ball is convex. Its control hull test is sufficient
    // but cannot decide all cases, especially after rounding a handle.
    if (inside)
        return true;
    const auto square = [&](Rational Point::*axis) {
        std::vector<Rational> coordinates;
        for (const auto &p : difference)
            coordinates.push_back(p.*axis);
        const auto v = detail::from_bezier(coordinates);
        return detail::multiply(v, v);
    };
    const auto error = detail::add(square(&Point::x), square(&Point::y));
    return nonnegative(detail::subtract({limit2}, error), cost);
}

struct Node {
    Point explicit_point;
    std::optional<Point> handle;
    std::optional<Point> implied;

    const Point &at(unsigned state) const { return state ? *implied : explicit_point; }
};

std::vector<Node> nodes(const Contour &contour) {
    std::vector<Node> out;
    out.reserve(contour.size());
    for (const auto &piece : contour) {
        auto &node = out.emplace_back();
        node.explicit_point = snap(piece.front());
        if (piece.size() == 3)
            node.handle = snap(piece[1]);
    }
    const auto *previous = &out.back();
    for (auto &node : out) {
        if (previous->handle && node.handle)
            node.implied = middle(*previous->handle, *node.handle);
        previous = &node;
    }
    return out;
}

void constrain(Edges &edges, const Node &a, const Node &b, const Segment &piece,
               const Rational &limit2, const ComparisonBudget &cost) {
    for (unsigned from = 0; from != 2; ++from) {
        for (unsigned to = 0; to != 2; ++to) {
            auto &ok = edges[from][to];
            if (!ok)
                continue;
            if ((from && !a.implied) || (to && !b.implied)) {
                ok = false;
                continue;
            }
            Segment q{a.at(from)};
            if (a.handle)
                q.push_back(*a.handle);
            q.push_back(b.at(to));
            if (piece.size() == 4)
                q = elevate(q);
            ok = fits(piece, q, limit2, cost);
        }
    }
}

// Fix the first state, then keep the cheapest prefix ending in each
// state. The final edge must return to that same first state.
std::optional<std::vector<unsigned>> solve(std::span<const Edges> edges, const ComparisonBudget &cost) {
    constexpr auto absent = std::numeric_limits<std::size_t>::max();
    std::size_t best = absent;
    std::optional<std::vector<unsigned>> answer;
    std::vector<std::array<unsigned, 2>> parent(edges.size());
    for (unsigned start = 0; start != 2; ++start) {
        std::array<std::size_t, 2> price{absent, absent};
        price[start] = 0;
        for (std::size_t i = 0; i < edges.size(); ++i) {
            cost.visit();
            std::array<std::size_t, 2> next{absent, absent};
            for (unsigned a = 0; a != 2; ++a) {
                if (price[a] == absent)
                    continue;
                const auto points = price[a] + (a == 0);
                for (unsigned b = 0; b != 2; ++b)
                    if (edges[i][a][b] && points < next[b]) {
                        next[b] = points;
                        parent[i][b] = a;
                    }
            }
            price = next;
        }
        if (price[start] < best) {
            best = price[start];
            auto &path = answer.emplace(edges.size());
            auto state = start;
            for (auto i = edges.size(); i > 0; --i) {
                state = parent[i - 1][state];
                path[i - 1] = state;
            }
        }
    }
    return answer;
}

void validate(std::span<const Outline> originals, const QuadraticPlan &candidate, const ComparisonBudget &cost) {
    if (originals.empty() || candidate.masters.size() != originals.size())
        throw StopReason::incompatible_masters;
    const auto &first = originals.front();
    for (std::size_t m = 0; m < originals.size(); ++m) {
        const auto &source = originals[m];
        const auto &output = candidate.masters[m];
        const auto in = cost.validate_input(source);
        const auto out = cost.validate_input(output);
        if (out > cost.limits.max_certificate_pieces - cost.stats.certificate_pieces)
            throw StopReason::certificate_limit;
        cost.stats.certificate_pieces += out;
        if (m == 0) {
            cost.stats.left_segments = in;
            cost.stats.right_segments = out;
        }
        for (const auto *outline : {&source, &output}) {
            if (outline->units_per_em != first.units_per_em)
                throw StopReason::incompatible_units;
            if (outline->frame != first.frame)
                throw StopReason::incompatible_frames;
            if (outline->contours.size() != first.contours.size())
                throw StopReason::incompatible_masters;
        }
        std::size_t index = 0;
        for (std::size_t c = 0; c < first.contours.size(); ++c) {
            const auto &a = source.contours[c];
            const auto &b = output.contours[c];
            if (a.size() != first.contours[c].size())
                throw StopReason::incompatible_masters;
            std::size_t cursor = 0;
            for (std::size_t j = 0; j < a.size(); ++j) {
                if (index >= candidate.ranges.size() || a[j].size() != first.contours[c][j].size())
                    throw StopReason::incompatible_masters;
                const auto &r = candidate.ranges[index++];
                if (r.contour != c || r.segment != j || r.first != cursor || !r.count ||
                    r.count > b.size() - cursor || (a[j].size() < 4 && r.count != 1))
                    throw StopReason::incompatible_masters;
                for (std::size_t k = 0; k < r.count; ++k)
                    if (b[cursor++].size() != (a[j].size() == 2 ? 2u : 3u))
                        throw StopReason::incompatible_masters;
            }
            if (cursor != b.size())
                throw StopReason::incompatible_masters;
        }
        if (index != candidate.ranges.size())
            throw StopReason::incompatible_masters;
    }
}
} // namespace

TrueTypePlanResult truetype_plan(std::span<const Outline> originals, const QuadraticPlan &candidate,
                                 const Rational &tolerance, const ComparisonLimits &limits, std::stop_token stop) {
    if (tolerance < 0)
        throw std::invalid_argument("Expected a nonnegative distance tolerance");
    TrueTypePlanResult result;
    const ComparisonBudget cost{limits, stop, result.stats};
    try {
        cost.visit();
        if (detail::bit_size(tolerance) > limits.max_coordinate_bits)
            throw StopReason::coordinate_bits;
        const auto limit2 = cost.bounded(tolerance * tolerance);
        validate(originals, candidate, cost);
        TrueTypePlan plan;
        plan.masters.resize(originals.size());
        std::size_t first = 0;
        for (std::size_t c = 0; c < originals.front().contours.size(); ++c) {
            const auto count = candidate.masters.front().contours[c].size();
            constexpr Edges all{{{true, true}, {true, true}}};
            std::vector<Edges> edges(count, all);
            std::vector<std::vector<Node>> grid;
            for (std::size_t m = 0; m < originals.size(); ++m) {
                cost.visit();
                const auto &row = grid.emplace_back(nodes(candidate.masters[m].contours[c]));
                const auto &source = originals[m].contours[c];
                for (std::size_t j = 0; j < source.size(); ++j) {
                    const auto &range = candidate.ranges[first + j];
                    for (std::size_t k = 0; k < range.count; ++k) {
                        const auto i = range.first + k;
                        const auto &s = source[j];
                        const auto &a = row[i], &b = row[(i + 1) % count];
                        cost.visit();
                        if (range.count == 1)
                            constrain(edges[i], a, b, s, limit2, cost);
                        else
                            constrain(edges[i], a, b, subsegment(s, Rational(k, range.count),
                                      Rational(k + 1, range.count)), limit2, cost);
                    }
                }
            }
            first += originals.front().contours[c].size();
            const auto mask = solve(edges, cost);
            if (!mask) {
                result.infeasible_contour = c;
                return result;
            }
            for (std::size_t m = 0; m < originals.size(); ++m) {
                auto &points = plan.masters[m].emplace_back();
                points.reserve(count);
                for (std::size_t i = 0; i < count; ++i) {
                    const auto &node = grid[m][i];
                    if (!(*mask)[i])
                        points.push_back({node.explicit_point, true});
                    if (node.handle)
                        points.push_back({*node.handle, false});
                }
                if (m == 0) {
                    plan.stored_points += points.size();
                    plan.implied_points += std::count(mask->begin(), mask->end(), 1u);
                }
            }
        }
        cost.visit();
        result.plan = std::move(plan);
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}
} // namespace glyphometry
