#include "comparison_budget.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <utility>

namespace glyphometry {
namespace {
using detail::ComparisonBudget;
using Integer = boost::multiprecision::cpp_int;
using Polynomial = std::array<Point, 4>;

Point interpolate(const Point& a, const Point& b, const Rational& t, ComparisonBudget& cost) {
    auto coordinate = [&](const Rational& x, const Rational& y) {
        return cost.bounded(x + cost.bounded(t * cost.bounded(y - x)));
    };
    return {coordinate(a.x, b.x), coordinate(a.y, b.y)};
}

// Power coefficients of the remaining oriented interval, with local parameter in [0,1].
Polynomial polynomial(const Segment& segment, bool reversed, const Rational& begin,
                      ComparisonBudget& cost) {
    std::array<Point, 4> points{};
    if (reversed) std::reverse_copy(segment.begin(), segment.end(), points.begin());
    else std::copy(segment.begin(), segment.end(), points.begin());
    const auto degree = segment.size() - 1;
    if (begin != 0) {
        auto levels = points;
        for (std::size_t n = degree; n > 0; --n) {
            for (std::size_t i = 0; i < n; ++i)
                levels[i] = interpolate(levels[i], levels[i + 1], begin, cost);
            points[n - 1] = levels[n - 1];
        }
    }
    Polynomial result{};
    result.front() = points.front();
    for (std::size_t k = 1; k <= degree; ++k) {
        for (std::size_t i = 0; i <= degree - k; ++i)
            points[i] = {cost.bounded(points[i + 1].x - points[i].x),
                         cost.bounded(points[i + 1].y - points[i].y)};
        const auto binomial = (k == 1 || k + 1 == degree) ? degree : 1;
        result[k] = {cost.bounded(points[0].x * binomial),
                     cost.bounded(points[0].y * binomial)};
    }
    return result;
}

std::optional<Integer> exact_root(const Integer& n, unsigned k, ComparisonBudget& cost) {
    if (k == 1 || n == 1) return n;
    if (k == 2) {
        const Integer root = sqrt(n);
        return root * root == n ? std::optional<Integer>(root) : std::nullopt;
    }
    Integer low = 1, high = Integer(1) << ((boost::multiprecision::msb(n) + 3) / 3);
    while (low <= high) {
        cost.visit();
        const Integer middle = (low + high) / 2;
        const Integer cube = middle * middle * middle;
        if (cube == n) return middle;
        if (cube < n) low = middle + 1;
        else high = middle - 1;
    }
    return std::nullopt;
}

// A successful result proves P(u) = Q(k*u) as polynomial maps, not merely at a knot.
std::optional<Rational> parameter_ratio(const Polynomial& p, const Polynomial& q,
                                        ComparisonBudget& cost) {
    if (p[0] != q[0]) return std::nullopt;
    unsigned k = 1;
    while (k < p.size() && p[k] == Point{} && q[k] == Point{}) ++k;
    if (k == p.size()) return Rational(1);
    if (q[k] == Point{}) return std::nullopt;
    const Rational value = q[k].x != 0 ? cost.bounded(p[k].x / q[k].x)
                                       : cost.bounded(p[k].y / q[k].y);
    if (value <= 0) return std::nullopt;
    const auto num = exact_root(numerator(value), k, cost);
    const auto den = exact_root(denominator(value), k, cost);
    if (!num || !den) return std::nullopt;
    const Rational ratio(*num, *den);
    Rational power = 1;
    for (unsigned i = 1; i < p.size(); ++i) {
        if (std::all_of(p.begin() + i, p.end(), [](const Point& c) { return c == Point{}; }) &&
            std::all_of(q.begin() + i, q.end(), [](const Point& c) { return c == Point{}; })) break;
        power = cost.bounded(power * ratio);
        if (p[i].x != cost.bounded(q[i].x * power) || p[i].y != cost.bounded(q[i].y * power))
            return std::nullopt;
    }
    return ratio;
}

bool constant_at(const Segment& segment, const Point& point) {
    return std::all_of(segment.begin(), segment.end(), [&](const Point& p) { return p == point; });
}

struct Cursor {
    const Contour& contour;
    bool reversed;
    std::size_t index, finished = 0;
    Rational begin = 0;

    std::size_t next(std::size_t i) const {
        return reversed ? (i ? i - 1 : contour.size() - 1) : (i + 1) % contour.size();
    }

    // The current segment is constant. Stop at the end of this circuit.
    std::size_t constant_run(ComparisonBudget& cost) const {
        std::size_t count = 1, i = index;
        const Point& point = contour[index].front();
        while (count < contour.size() - finished) {
            cost.visit();
            i = next(i);
            if (!constant_at(contour[i], point)) break;
            ++count;
        }
        return count;
    }

    PieceInterval take(const Rational& end, ComparisonBudget& cost) {
        PieceInterval interval{index, begin, end};
        if (reversed) {
            interval.begin = cost.bounded(1 - begin);
            interval.end = cost.bounded(1 - end);
        }
        begin = end;
        if (end == 1) {
            ++finished;
            begin = 0;
            index = next(index);
        }
        return interval;
    }
};

std::optional<std::vector<PieceMatch>> align(Cursor a, Cursor b, ComparisonBudget& cost) {
    std::vector<PieceMatch> pieces;
    auto append = [&](const Rational& end_a, const Rational& end_b) {
        if (pieces.size() >= cost.limits.max_certificate_pieces - cost.stats.certificate_pieces)
            throw StopReason::certificate_limit;
        pieces.push_back({a.take(end_a, cost), b.take(end_b, cost)});
    };
    while (a.finished != a.contour.size() && b.finished != b.contour.size()) {
        cost.visit();
        const auto& left = a.contour[a.index];
        const auto& right = b.contour[b.index];
        if (a.begin == 0 && b.begin == 0 &&
            constant_at(left, left.front()) && constant_at(right, left.front())) {
            const auto n = a.constant_run(cost);
            const auto m = b.constant_run(cost);
            // Pair the common prefix. Tile the last segment on the shorter
            // side by the remaining constant segments on the longer side.
            const auto prefix = std::min(n, m) - 1;
            for (std::size_t i = 0; i < prefix; ++i) {
                cost.visit();
                append(1, 1);
            }
            const auto remaining = std::max(n, m) - prefix;
            for (std::size_t i = 1; i <= remaining; ++i) {
                cost.visit();
                const Rational t = cost.bounded(Rational(i, remaining));
                append(n < m ? t : Rational(1), m < n ? t : Rational(1));
            }
            continue;
        }
        const bool same_whole = a.begin == 0 && b.begin == 0 && left.size() == right.size() &&
            (b.reversed ? std::equal(left.begin(), left.end(), right.rbegin()) : left == right);
        Rational end_a = 1, end_b = 1;
        if (!same_whole) {
            const auto p = polynomial(left, false, a.begin, cost);
            const auto q = polynomial(right, b.reversed, b.begin, cost);
            const auto ratio = parameter_ratio(p, q, cost);
            if (!ratio) return std::nullopt;
            if (*ratio < 1) end_b = cost.bounded(b.begin + cost.bounded(cost.bounded(1 - b.begin) * *ratio));
            if (*ratio > 1) end_a = cost.bounded(a.begin + cost.bounded(cost.bounded(1 - a.begin) / *ratio));
        }
        append(end_a, end_b);
    }
    if (a.finished != a.contour.size() || b.finished != b.contour.size())
        return std::nullopt;
    return pieces;
}

struct Anchor { std::size_t contour, segment; };

std::optional<RepresentationProof> match(const Outline& a, const Outline& b, bool reversed,
                                         ComparisonBudget& cost) {
    std::map<Point, std::vector<Anchor>> anchors;
    for (std::size_t j = 0; j < b.contours.size(); ++j) {
        const auto& contour = b.contours[j];
        for (std::size_t k = 0; k < contour.size(); ++k) {
            cost.visit();
            anchors[reversed ? contour[k].back() : contour[k].front()].push_back({j, k});
        }
    }
    RepresentationProof proof{reversed, {}};
    std::vector<bool> used(b.contours.size());
    for (std::size_t i = 0; i < a.contours.size(); ++i) {
        const auto& contour = a.contours[i];
        bool matched = false;
        for (std::size_t k = 0; !matched && k < contour.size(); ++k) {
            cost.visit();
            auto it = anchors.find(contour[k].front());
            if (it == anchors.end()) continue;
            for (const Anchor anchor : it->second) {
                cost.visit();
                if (used[anchor.contour]) continue;
                const auto& target = b.contours[anchor.contour];
                if (auto pieces = align({contour, false, k}, {target, reversed, anchor.segment}, cost)) {
                    cost.stats.certificate_pieces += pieces->size();
                    proof.contours.push_back({i, anchor.contour, std::move(*pieces)});
                    used[anchor.contour] = true;
                    matched = true;
                    break;
                }
            }
        }
        if (!matched) return std::nullopt;
    }
    return proof;
}

} // namespace

std::optional<Segment> detail::join_polynomial(const Segment& a, const Segment& b, ComparisonBudget& cost) {
    return join_polynomial(a, b, cost, nullptr);
}

std::optional<Segment> detail::join_polynomial(const Segment& a, const Segment& b, ComparisonBudget& cost,
                                               Rational* parameter) {
    // A(1+s) = B(r*s) identifies a common polynomial across the knot.
    // Comparing all Taylor coefficients also handles a stationary joint.
    auto p = polynomial(a, true, 0, cost);
    p[1] = {-p[1].x, -p[1].y};
    p[3] = {-p[3].x, -p[3].y};
    const auto ratio = parameter_ratio(p, polynomial(b, false, 0, cost), cost);
    if (!ratio) return std::nullopt;
    const Rational end = cost.bounded(1 + 1 / *ratio);
    Segment row = a, result{row.front()};
    while (row.size() > 1) {
        for (std::size_t i = 1; i < row.size(); ++i)
            row[i-1] = interpolate(row[i-1], row[i], end, cost);
        row.pop_back();
        result.push_back(row.front());
    }
    if (parameter) *parameter = cost.bounded(1 / end);
    return result;
}

std::optional<RepresentationProof> detail::find_representation(const Outline& a, const Outline& b,
                                                               ComparisonBudget& cost) {
    if (a.contours.size() != b.contours.size()) return std::nullopt;
    if (a.contours == b.contours) {
        RepresentationProof proof;
        for (std::size_t i = 0; i < a.contours.size(); ++i) {
            ContourMatch contour{i, i, {}};
            for (std::size_t j = 0; j < a.contours[i].size(); ++j) {
                cost.visit();
                if (cost.stats.certificate_pieces >= cost.limits.max_certificate_pieces)
                    throw StopReason::certificate_limit;
                ++cost.stats.certificate_pieces;
                contour.pieces.push_back({{j, 0, 1}, {j, 0, 1}});
            }
            proof.contours.push_back(std::move(contour));
        }
        return proof;
    }
    for (bool reversed : {false, true}) {
        cost.stats.certificate_pieces = 0;
        if (auto proof = match(a, b, reversed, cost)) return proof;
    }
    cost.stats.certificate_pieces = 0;
    return std::nullopt;
}

RepresentationResult compare_representation(const Outline& a, const Outline& b,
                                            const ComparisonLimits& limits, std::stop_token stop) {
    RepresentationResult result;
    ComparisonBudget cost{limits, stop, result.stats};
    try {
        result.stats.left_segments = cost.validate_input(a);
        result.stats.right_segments = cost.validate_input(b);
        if (a.units_per_em != b.units_per_em) throw StopReason::incompatible_units;
        if (a.frame != b.frame) throw StopReason::incompatible_frames;
        result.input_status = InputStatus::supported;
        if (auto proof = detail::find_representation(a, b, cost)) {
            result.proof = std::move(proof);
            result.decision = Decision::proved_equal;
            result.proof_kind = ProofKind::representation;
            return result;
        }
        throw StopReason::unresolved_representation;
    } catch (StopReason reason) {
        result.stats.certificate_pieces = 0;
        detail::record_stop(result, reason);
    }
    return result;
}
} // namespace glyphometry
