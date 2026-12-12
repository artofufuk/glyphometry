#include "comparison_budget.hpp"
#include "bezier_split.hpp"
#include "winding.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {

using detail::ComparisonBudget;
using detail::halves;
constexpr std::size_t point_query_limit = 8192;
constexpr unsigned subdivision_limit = 24;
constexpr std::size_t polygon_pair_limit = 18000;
constexpr std::size_t slab_visit_limit = 200000;
constexpr std::size_t witness_limit = 32;

Result decision(Decision outcome, std::string method, ProofKind kind = ProofKind::none,
                StopReason reason = StopReason::none) {
    Result result;
    result.outcome = outcome;
    result.proof_kind = kind;
    result.stop_reason = reason;
    result.decision = outcome == Decision::proved_equal ? "equal" :
                      outcome == Decision::proved_different ? "different" : "inconclusive";
    result.method = std::move(method);
    return result;
}

Point difference(const Point &from, const Point &to) { return {to.x - from.x, to.y - from.y}; }

Point shifted(const Point &p, const Point &delta, const Rational &multiple) {
    return {p.x + multiple * delta.x, p.y + multiple * delta.y};
}

Point middle(const Point &a, const Point &b) { return {(a.x + b.x) / 2, (a.y + b.y) / 2}; }

Rational cross(const Point &a, const Point &b) { return a.x * b.y - a.y * b.x; }

struct Box {
    Rational xmin, xmax, ymin, ymax;

    explicit Box(const Point &p) : xmin(p.x), xmax(p.x), ymin(p.y), ymax(p.y) {}

    void include(const Point &p) {
        xmin = std::min(xmin, p.x);
        xmax = std::max(xmax, p.x);
        ymin = std::min(ymin, p.y);
        ymax = std::max(ymax, p.y);
    }
};

Box box_of(const Contour &pieces) {
    Box box(pieces.front().front());
    for (const auto &segment : pieces)
        for (const auto &p : segment)
            box.include(p);
    return box;
}

std::size_t validate(const Outline &outline) {
    if (!outline.units_per_em || outline.frame.empty())
        throw std::invalid_argument(
            "An outline needs positive units per em and a coordinate frame");
    std::size_t count = 0;
    for (const auto &contour : outline.contours) {
        if (contour.empty())
            throw std::invalid_argument("Empty contour");
        for (const auto &segment : contour)
            if (segment.size() < 2 || segment.size() > 4)
                throw std::invalid_argument("Expected a line, quadratic or cubic segment");
        const Point *previous = &contour.back().back();
        for (const auto &segment : contour) {
            if (*previous != segment.front())
                throw std::invalid_argument("Discontinuous or open contour");
            previous = &segment.back();
        }
        count += contour.size();
    }
    return count;
}

Contour flatten(const Outline &outline, std::size_t count) {
    Contour pieces;
    pieces.reserve(count);
    for (const auto &contour : outline.contours)
        pieces.insert(pieces.end(), contour.begin(), contour.end());
    return pieces;
}

int height_change(const Point &a, const Point &b, const Point &query) {
    return int(b.y > query.y) - int(a.y > query.y);
}

std::optional<int> contribution(const Segment &segment, const Point &query, unsigned depth,
                                std::size_t &visits, const ComparisonBudget* cost) {
    if (cost) cost->visit();
    if (visits >= point_query_limit)
        return std::nullopt;
    ++visits;
    const auto &a = segment.front();
    const auto &b = segment.back();
    if (a == query || b == query)
        return std::nullopt;
    Box box(a);
    for (const auto &point : segment)
        box.include(point);
    if (query.y < box.ymin || query.y > box.ymax || query.x > box.xmax)
        return 0;
    if (query.x < box.xmin)
        return height_change(a, b, query);
    if (segment.size() == 2) {
        const auto orientation = cross(difference(a, b), difference(a, query));
        if (orientation == 0)
            return std::nullopt; // query lies in the control box
        if (a.y <= query.y && query.y < b.y && orientation > 0)
            return 1;
        if (b.y <= query.y && query.y < a.y && orientation < 0)
            return -1;
        return 0;
    }
    if (depth >= subdivision_limit)
        return std::nullopt;
    const auto [left, right] = halves(segment);
    const auto first = contribution(left, query, depth + 1, visits, cost);
    if (!first)
        return std::nullopt;
    const auto second = contribution(right, query, depth + 1, visits, cost);
    if (!second)
        return std::nullopt;
    return *first + *second;
}

std::optional<int> winding(const Outline &outline, const Point &point, const ComparisonBudget* cost = nullptr) {
    std::size_t visits = 0;
    int total = 0;
    for (const auto &contour : outline.contours)
        for (const auto &segment : contour) {
            auto n = contribution(segment, point, 0, visits, cost);
            if (!n)
                return std::nullopt;
            total += *n;
        }
    return total;
}

std::optional<Result> witness(const Outline &a, const Outline &b, const Point &p, const ComparisonBudget& cost,
                              std::size_t* unknown = nullptr) {
    const auto old = winding(a, p, &cost);
    if (!old) {
        if (unknown) ++*unknown;
        return std::nullopt;
    }
    const auto current = winding(b, p, &cost);
    if (!current && unknown) ++*unknown;
    if (!current || (*old == 0) == (*current == 0))
        return std::nullopt;
    auto found = decision(Decision::proved_different, "interior_witness", ProofKind::interior_witness);
    found.witness = p;
    found.winding = std::array{*old, *current};
    return found;
}

using Chain = std::map<Segment, int>;

// A segment and its exact reverse have opposite winding away from their trace.
Chain directed_chain(const Contour &pieces) {
    Chain chain;
    for (const auto &segment : pieces) {
        Segment reverse(segment.rbegin(), segment.rend());
        if (segment < reverse)
            ++chain[segment];
        else if (reverse < segment)
            --chain[std::move(reverse)];
    }
    std::erase_if(chain, [](const auto &item) { return item.second == 0; });
    return chain;
}

bool same_chain(const Chain &a, const Chain &b) {
    if (a.size() != b.size())
        return false;
    if (a.empty())
        return true;
    int sign = a.begin()->second == b.begin()->second ? 1 : -1;
    return std::equal(a.begin(), a.end(), b.begin(), [sign](const auto &x, const auto &y) {
        return x.first == y.first && x.second == sign * y.second;
    });
}

std::optional<Point> translation(const Contour &left, const Contour &right) {
    if (left.size() != right.size() || left.empty())
        return std::nullopt;
    const auto order = [](const Segment &a, const Segment &b) { return a.front() < b.front(); };
    Point delta = difference(std::min_element(left.begin(), left.end(), order)->front(),
                             std::min_element(right.begin(), right.end(), order)->front());
    if (delta == Point{})
        return std::nullopt;
    Contour moved = left;
    for (auto &seg : moved)
        for (auto &p : seg) {
            p.x += delta.x;
            p.y += delta.y;
        }
    Contour target = right;
    std::sort(target.begin(), target.end());
    std::sort(moved.begin(), moved.end());
    if (moved == target)
        return delta;
    for (auto &seg : moved)
        std::reverse(seg.begin(), seg.end());
    std::sort(moved.begin(), moved.end());
    return moved == target ? std::optional<Point>(delta) : std::nullopt;
}

std::optional<Result> translation_witness(const Outline &a, const Outline &b, const Contour &pieces,
                                          const Point &delta, const ComparisonBudget& cost) {
    std::vector<std::pair<Rational, std::size_t>> spans;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const auto &seg = pieces[i];
        spans.emplace_back(abs(cross(difference(seg.front(), seg.back()), delta)), i);
    }
    std::stable_sort(spans.begin(), spans.end(),
                     [](const auto &x, const auto &y) { return x.first > y.first; });
    for (std::size_t i = 0; i < std::min(spans.size(), witness_limit); ++i) {
        Point p = halves(pieces[spans[i].second]).first.back();
        if (auto found = witness(a, b, shifted(p, delta, Rational(1) / 2), cost))
            return found;
    }

    // Bisection on integer multiples of delta keeps one interior and one
    // exterior lattice point. No convexity or monotonic membership is required.
    const Box box = box_of(pieces);
    const bool horizontal = abs(delta.x) >= abs(delta.y);
    const Rational step = horizontal ? delta.x : delta.y;
    const Rational low = horizontal ? box.xmin : box.ymin;
    const Rational high = horizontal ? box.xmax : box.ymax;
    constexpr std::array<std::array<int, 2>, 7> seeds{
        {{3, 3}, {5, 5}, {1, 1}, {5, 1}, {1, 5}, {2, 4}, {4, 2}}};
    for (auto [i, j] : seeds) {
        Point p{box.xmin + (box.xmax - box.xmin) * i / 6, box.ymin + (box.ymax - box.ymin) * j / 6};
        if (winding(a, p, &cost).value_or(0) == 0)
            continue;
        const Rational origin = horizontal ? p.x : p.y;
        const Rational extent = step > 0 ? Rational(high - origin) : Rational(origin - low);
        const Rational ratio = extent / abs(step);
        const boost::multiprecision::cpp_int bound = numerator(ratio) / denominator(ratio) + 1;
        if (bound > std::numeric_limits<std::uint64_t>::max())
            continue;
        std::uint64_t inside = 0, outside = bound.convert_to<std::uint64_t>();
        while (outside - inside > 1) {
            auto n = inside + (outside - inside) / 2;
            auto membership = winding(a, shifted(p, delta, n), &cost);
            if (!membership)
                break;
            if (*membership)
                inside = n;
            else
                outside = n;
        }
        if (outside - inside == 1)
            if (auto found = witness(a, b, shifted(p, delta, outside), cost))
                return found;
    }
    return std::nullopt;
}

struct Edge {
    Point start, end, direction;
    int side;
};

Result polygons(const Contour &left, const Contour &right, const ComparisonBudget& cost) {
    std::vector<Edge> edges;
    std::set<Rational> levels;
    for (int side = 0; side < 2; ++side) {
        for (const auto &seg : (side == 0 ? left : right)) {
            const auto &a = seg.front();
            const auto &b = seg.back();
            levels.insert(a.y);
            levels.insert(b.y);
            if (a.y != b.y)
                edges.push_back({a, b, difference(a, b), side});
        }
    }
    const auto size = edges.size();
    // Edges with disjoint open height ranges cannot exchange order
    // inside a slab. Endpoint contacts are already in levels.
    const auto bottom = [](const Edge &e) -> const Rational & {
        return std::min(e.start.y, e.end.y);
    };
    std::sort(edges.begin(), edges.end(), [&](const Edge &a, const Edge &b) {
        return bottom(a) < bottom(b);
    });
    std::size_t pairs = 0;
    for (std::size_t i = 0; i < size; ++i) {
        const auto &a = edges[i];
        const auto &top = std::max(a.start.y, a.end.y);
        for (std::size_t j = i + 1; j < size && bottom(edges[j]) < top; ++j) {
            cost.visit();
            if (++pairs > polygon_pair_limit)
                return decision(Decision::inconclusive, "polygon_pair_budget", ProofKind::none,
                                StopReason::polygon_pair_limit);
            const auto &b = edges[j];
            const Rational det = cross(a.direction, b.direction);
            if (!det)
                continue;
            Point offset = difference(a.start, b.start);
            const Rational t = cross(offset, b.direction) / det;
            const Rational u = cross(offset, a.direction) / det;
            if (0 < t && t < 1 && 0 < u && u < 1)
                levels.insert(a.start.y + t * a.direction.y);
        }
    }
    if (levels.size() < 2)
        return decision(Decision::proved_equal, "complete_polygon_slabs", ProofKind::polygon_slabs);
    if (size && levels.size() - 1 > slab_visit_limit / size)
        return decision(Decision::inconclusive, "polygon_slab_budget", ProofKind::none, StopReason::polygon_slab_limit);
    for (auto hi = std::next(levels.begin()); hi != levels.end(); ++hi) {
        const Rational y = (*std::prev(hi) + *hi) / 2;
        std::map<Rational, std::array<int, 2>> events;
        for (const auto &e : edges) {
            cost.visit();
            if (std::min(e.start.y, e.end.y) < y && y < std::max(e.start.y, e.end.y)) {
                const Rational x = e.start.x + (y - e.start.y) * e.direction.x / e.direction.y;
                events[x][e.side] += e.direction.y > 0 ? -1 : 1;
            }
        }
        std::optional<Rational> previous;
        std::array<int, 2> w{};
        for (const auto &[x, change] : events) {
            if (previous && (w[0] == 0) != (w[1] == 0)) {
                auto found = decision(Decision::proved_different, "polygon_slab_witness", ProofKind::interior_witness);
                found.witness = Point{(*previous + x) / 2, y};
                found.winding = w;
                return found;
            }
            w[0] += change[0];
            w[1] += change[1];
            previous = x;
        }
        if (w[0] || w[1])
            throw std::logic_error("A closed polygon has nonzero exterior winding");
    }
    return decision(Decision::proved_equal, "complete_polygon_slabs", ProofKind::polygon_slabs);
}

Result compare_curves(const Outline &a, const Outline &b, const Contour &left,
                      const Contour &right, const ComparisonBudget& cost) {
    std::set<Point> candidates;
    for (auto *outline : {&a, &b})
        for (const auto &contour : outline->contours) {
            Box bounds = box_of(contour);
            candidates.insert({(bounds.xmin + bounds.xmax) / 2, (bounds.ymin + bounds.ymax) / 2});
        }

    if (!left.empty() && !right.empty()) {
        for (bool horizontal : {true, false}) {
            auto less = [horizontal](const Segment &a, const Segment &b) {
                const auto &p = a.front();
                const auto &q = b.front();
                if (horizontal)
                    return p < q;
                return p.y < q.y || (p.y == q.y && p.x < q.x);
            };
            const auto [lmin, lmax] = std::minmax_element(left.begin(), left.end(), less);
            const auto [rmin, rmax] = std::minmax_element(right.begin(), right.end(), less);
            if (lmin->front() != rmin->front())
                candidates.insert(middle(lmin->front(), rmin->front()));
            if (lmax->front() != rmax->front())
                candidates.insert(middle(lmax->front(), rmax->front()));
        }
    }
    std::size_t tried = 0, unknown = 0;
    for (const auto &p : candidates) {
        if (tried == witness_limit) break;
        ++tried;
        if (auto found = witness(a, b, p, cost, &unknown))
            return *found;
    }
    std::set<Rational> xs, ys;
    for (const auto *group : {&left, &right})
        for (const auto &segment : *group)
            for (const auto &p : segment) {
                xs.insert(p.x);
                ys.insert(p.y);
            }
    const bool has_grid = xs.size() > 1 && ys.size() > 1;
    const bool grid_admitted = has_grid && xs.size() - 1 <= 100 / (ys.size() - 1);
    if (grid_admitted) {
        for (auto y = std::next(ys.begin()); y != ys.end(); ++y)
            for (auto x = std::next(xs.begin()); x != xs.end(); ++x) {
                ++tried;
                Point p{(*x + *std::prev(x)) / 2, (*y + *std::prev(y)) / 2};
                if (auto found = witness(a, b, p, cost, &unknown))
                    return *found;
            }
    }
    auto result = decision(Decision::inconclusive, "unresolved_curves", ProofKind::none, StopReason::unresolved_curves);
    result.reason = !has_grid ? "grid_empty" : grid_admitted ? "grid_searched" : "grid_skipped_size";
    result.reason += candidates.size() > witness_limit ? ";candidate_cap" : ";candidate_set_exhausted";
    result.reason += tried == 0 ? ";no_candidates" : unknown == 0 ? ";all_memberships_classified" :
                     unknown == tried ? ";all_queries_ambiguous" : ";some_queries_ambiguous";
    return result;
}

} // namespace

std::optional<int> winding_at(const Outline &outline, const Point &point) {
    // Standalone queries must distinguish a point on the trace from a
    // stopped comparison. Certificate searches keep their own visit limits.
    validate(outline);
    std::int64_t total = 0;
    for (const auto &contour : outline.contours)
        for (const auto &segment : contour) {
            const auto count = detail::ray_winding(segment, point);
            if (!count)
                return std::nullopt;
            total += *count;
        }
    if (!std::in_range<int>(total))
        throw std::overflow_error("Winding exceeds the result range");
    return static_cast<int>(total);
}

std::optional<Result> detail::confirm_interior(const Outline& a, const Outline& b, const Point& p,
                                               const ComparisonBudget& cost) {
    return witness(a, b, p, cost);
}

namespace {
std::string stop_label(StopReason stop) {
    switch (stop) {
    case StopReason::invalid_outline: return "invalid_outline";
    case StopReason::incompatible_units: return "different_units_per_em";
    case StopReason::incompatible_frames: return "different_coordinate_frames";
    case StopReason::contour_limit: return "contour_budget";
    case StopReason::segment_limit: return "segment_budget";
    case StopReason::coordinate_bits: return "coordinate_bit_budget";
    case StopReason::intermediate_bits: return "intermediate_bit_budget";
    case StopReason::work_limit: return "operation_budget";
    case StopReason::time_limit: return "time_budget";
    case StopReason::incompatible_masters: return "incompatible_masters";
    case StopReason::certificate_limit: return "certificate_budget";
    case StopReason::cancelled: return "cancelled";
    case StopReason::unresolved_representation: return "unresolved_representation";
    case StopReason::unresolved_curves: return "unresolved_curves";
    case StopReason::polygon_pair_limit: return "polygon_pair_budget";
    case StopReason::polygon_slab_limit: return "polygon_slab_budget";
    case StopReason::witness_limit: return "explicit_witness_budget";
    case StopReason::none: return "none";
    }
    throw std::logic_error("Unknown stop reason");
}

Result classify(const Outline& a, const Outline& b, const std::vector<Point>& witnesses,
                ComparisonBudget& cost) {
    const auto na = cost.stats.left_segments, nb = cost.stats.right_segments;
    if (a.contours == b.contours)
        return decision(Decision::proved_equal, "directed_primitive_chain", ProofKind::primitive_chain);
    if (std::max(na, nb) > cost.limits.max_search_segments)
        return decision(Decision::inconclusive, "segment_budget", ProofKind::none, StopReason::segment_limit);
    cost.visit(na);
    cost.visit(nb);
    const auto left = flatten(a, na), right = flatten(b, nb);
    if (same_chain(directed_chain(left), directed_chain(right)))
        return decision(Decision::proved_equal, "directed_primitive_chain", ProofKind::primitive_chain);

    // Conservative size bound for slab vertices, depth-24 dyadic hulls and translated queries.
    // See docs/geometry.md#representation-equivalence for the derivation. Input validation already bounded each operand.
    for (std::size_t i = 0; i < std::min(witnesses.size(), witness_limit); ++i) {
        const auto& p = witnesses[i];
        auto bits = std::max(detail::bit_size(p.x), detail::bit_size(p.y));
        if (bits > cost.limits.max_coordinate_bits) throw StopReason::coordinate_bits;
        cost.stats.max_input_bits = std::max(cost.stats.max_input_bits, bits);
    }
    if (cost.limits.max_intermediate_bits < 1024 ||
        cost.stats.max_input_bits > (cost.limits.max_intermediate_bits - 1024) / 128)
        throw StopReason::intermediate_bits;

    const auto delta = translation(left, right);
    auto search = [&]() -> Result {
        for (std::size_t i = 0; i < witnesses.size(); ++i) {
            if (i == witness_limit)
                return decision(Decision::inconclusive, "explicit_witness_budget", ProofKind::none, StopReason::witness_limit);
            if (auto found = witness(a, b, witnesses[i], cost)) return *found;
        }
        if (delta)
            if (auto found = translation_witness(a, b, left, *delta, cost)) return *found;
        auto is_line = [](const Segment& s) { return s.size() == 2; };
        if (std::all_of(left.begin(), left.end(), is_line) && std::all_of(right.begin(), right.end(), is_line))
            return polygons(left, right, cost);
        return compare_curves(a, b, left, right, cost);
    };
    auto result = search();
    if (delta && result.outcome == Decision::proved_different) {
        result.method = "translated_witness";
        result.translation = *delta;
    }
    return result;
}

RegionResult compare_impl(const Outline& a, const Outline& b, const ComparisonLimits& limits,
                          std::stop_token stop, const std::vector<Point>& witnesses, bool want_proof) {
    RegionResult result;
    ComparisonBudget cost{limits, stop, result.stats};
    std::optional<std::size_t> spatial_start;
    try {
        result.stats.left_segments = cost.validate_input(a);
        result.stats.right_segments = cost.validate_input(b);
        if (a.units_per_em != b.units_per_em) throw StopReason::incompatible_units;
        if (a.frame != b.frame) throw StopReason::incompatible_frames;
        result.input_status = InputStatus::supported;
        result.detail = classify(a, b, witnesses, cost);
        const bool need_certificate = want_proof && result.detail.outcome == Decision::proved_equal;
        const bool seek_equality = result.detail.stop_reason == StopReason::unresolved_curves ||
                                   result.detail.stop_reason == StopReason::segment_limit;
        if (need_certificate || seek_equality) {
            if (auto proof = detail::find_representation(a, b, cost)) {
                result.detail = decision(Decision::proved_equal, "exact_bezier_representation", ProofKind::representation);
                result.proof = std::move(proof);
            }
        }
        if (limits.enable_spatial_witness && result.detail.stop_reason == StopReason::unresolved_curves) {
            spatial_start = result.stats.work;
            detail::search_spatial(a, b, cost, result.detail);
        }
        cost.visit(0);
    } catch (StopReason reason) {
        result.stats.certificate_pieces = 0;
        detail::record_stop(result, reason);
        const std::string prior = spatial_start ? result.detail.reason : "";
        result.detail = decision(Decision::inconclusive, stop_label(reason), ProofKind::none, reason);
        if (spatial_start) result.detail.reason = prior + ";spatial_" + stop_label(reason);
        result.proof.reset();
    }
    if (spatial_start) {
        result.stats.spatial_work = result.stats.work - *spatial_start;
        result.detail.spatial_stats = result.stats;
    }
    result.decision = result.detail.outcome;
    result.proof_kind = result.detail.proof_kind;
    result.stop_reason = result.detail.stop_reason;
    return result;
}
} // namespace

RegionResult compare_region(const Outline& a, const Outline& b, const ComparisonLimits& limits,
                            std::stop_token stop, const std::vector<Point>& witnesses) {
    return compare_impl(a, b, limits, stop, witnesses, true);
}

Result compare(const Outline &a, const Outline &b, const std::vector<Point> &witnesses) {
    auto result = compare_impl(a, b, {}, {}, witnesses, false);
    if (result.input_status == InputStatus::invalid)
        throw std::invalid_argument("Expected closed, continuous line/quadratic/cubic contours and a coordinate frame");
    return std::move(result.detail);
}
} // namespace glyphometry
