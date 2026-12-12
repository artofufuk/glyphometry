#include <glyphometry/ink.hpp>
#include <glyphometry/verifier.hpp>
#include "bezier_split.hpp"
#include "ink_sweep.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>

namespace glyphometry {
namespace {

using detail::ComparisonBudget;
using ink::Edge;
using ink::Winding;

struct Leaf {
    Segment curve;
    unsigned channel;
    std::uint8_t depth{};
    std::size_t group{};
};

Rational turn(const Point &a, const Point &b, const Point &p) {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

Segment convex_hull(Segment points) {
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
    if (points.size() < 3)
        return points;
    Segment hull;
    auto append = [&](const Point &p, std::size_t start) {
        while (hull.size() > start + 1 && turn(hull[hull.size() - 2], hull.back(), p) <= 0)
            hull.pop_back();
        hull.push_back(p);
    };
    for (const auto &p : points)
        append(p, 0);
    const auto start = hull.size() - 1;
    for (std::size_t i = points.size() - 1; i > 0; --i)
        append(points[i - 1], start);
    hull.pop_back();
    return hull;
}

// A separating line may touch either closed hull. Corrections only
// require disjoint open interiors. The two directions of a line segment
// test both of its supporting half-planes.
bool separates(const Segment &h, const Segment &other) {
    for (std::size_t i = 0; i < h.size(); ++i) {
        const auto &a = h[i], &b = h[(i + 1) % h.size()];
        if (std::none_of(other.begin(), other.end(), [&](const Point &p) { return turn(a, b, p) > 0; }))
            return true;
    }
    return false;
}

// A strictly increasing projection and strictly one-sided interior make
// the curve followed by its reversed chord a simple Jordan curve.
bool lens(const Segment &s) {
    const auto &a = s.front(), &b = s.back();
    if (a == b)
        return false;
    const Rational dx = b.x - a.x, dy = b.y - a.y;
    for (std::size_t i = 1; i < s.size(); ++i)
        if ((s[i].x - s[i - 1].x) * dx + (s[i].y - s[i - 1].y) * dy < 0)
            return false;
    return turn(a, b, s[1]) * turn(a, b, s[2]) >= 0;
}

// Translate P0 to zero and integrate (x dy - y dx)/2 for a cubic.
// The return chord has zero integral in these coordinates.
Rational signed_lens(const Segment &s) {
    return 3 * (turn(s[0], s[1], s[2]) + turn(s[0], s[1], s[3]) + 2 * turn(s[0], s[2], s[3])) / 20;
}

struct Patch {
    Segment curve, hull;
    Winding count{};
    Rational xmin{}, xmax{}, ymin{}, ymax{};
    Rational integral{}, error{};
    bool isolated{};

    explicit Patch(Segment s) : curve(std::move(s)), hull(convex_hull(curve)) {
        xmin = xmax = curve.front().x;
        ymin = ymax = curve.front().y;
        for (const auto &p : curve) {
            xmin = std::min(xmin, p.x);
            xmax = std::max(xmax, p.x);
            ymin = std::min(ymin, p.y);
            ymax = std::max(ymax, p.y);
        }
    }

    bool active() const { return count != Winding{} && hull.size() > 1; }

    void bound(const std::optional<InkWindow> &window, const ComparisonBudget &budget) {
        if (!active() || hull.size() < 3)
            return;
        if (window &&
            (xmax <= window->xmin || xmin >= window->xmax || ymax <= window->ymin || ymin >= window->ymax))
            return;
        if (lens(curve)) {
            integral = budget.bounded(signed_lens(curve));
            error = abs(integral);
            isolated = true;
        } else {
            for (std::size_t i = 2; i < hull.size(); ++i)
                error = budget.bounded(error + turn(hull[0], hull[i - 1], hull[i]) / 2);
        }
    }
};

std::vector<Patch> collect(std::vector<Leaf> &leaves, const std::optional<InkWindow> &window,
                           const ComparisonBudget &budget) {
    std::vector<Patch> patches;
    std::map<Segment, std::size_t> index;
    for (auto &leaf : leaves) {
        budget.visit();
        auto s = leaf.curve;
        // A collinear excursion, even one that backtracks past an endpoint,
        // has the same winding as its chord off a set of area zero.
        if (s.size() > 2 && convex_hull(s).size() < 3)
            s = {s.front(), s.back()};
        Segment reversed(s.rbegin(), s.rend());
        const int sign = reversed < s ? -1 : 1;
        if (sign < 0)
            s.swap(reversed);
        auto [it, inserted] = index.try_emplace(s, patches.size());
        if (inserted)
            patches.emplace_back(std::move(s));
        leaf.group = it->second;
        auto &w = patches[leaf.group].count;
        (leaf.channel == 0 ? w.a : w.b) += sign;
    }
    if (window) {
        const auto &[x, y, r, t] = *window;
        const Point corners[]{{x, y}, {r, y}, {r, t}, {x, t}, {x, y}};
        for (unsigned i = 0; i < 4; ++i)
            patches.emplace_back(Segment{corners[i], corners[i + 1]}).count.clip = 1;
    }
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < patches.size(); ++i) {
        patches[i].bound(window, budget);
        if (patches[i].active())
            order.push_back(i);
    }
    std::sort(order.begin(), order.end(), [&](auto a, auto b) { return patches[a].xmin < patches[b].xmin; });
    for (std::size_t i = 0; i < order.size(); ++i) {
        auto &a = patches[order[i]];
        for (std::size_t j = i + 1; j < order.size(); ++j) {
            auto &b = patches[order[j]];
            if (b.xmin > a.xmax)
                break;
            budget.visit();
            if ((!a.isolated && !b.isolated) || b.xmin == a.xmax || a.xmin >= b.xmax || a.ymax <= b.ymin ||
                b.ymax <= a.ymin)
                continue;
            if (!separates(a.hull, b.hull) && !separates(b.hull, a.hull))
                a.isolated = b.isolated = false;
        }
    }
    return patches;
}

std::vector<Patch> refine(std::vector<Leaf> &leaves, const InkOptions &options, const ComparisonBudget &budget) {
    for (;;) {
        auto patches = collect(leaves, options.window, budget);
        Rational total{}, largest{};
        for (const auto &p : patches)
            if (!p.isolated)
                total = budget.bounded(total + p.error);
        if (2 * total <= options.max_area_width)
            return patches;
        for (const auto &leaf : leaves) {
            const auto &p = patches[leaf.group];
            if (!p.isolated && leaf.depth < options.max_depth)
                largest = std::max(largest, p.error);
        }
        if (!largest)
            return patches;
        auto split = [&](const Leaf &leaf) {
            const auto &p = patches[leaf.group];
            return !p.isolated && leaf.depth < options.max_depth && 4 * p.error >= largest;
        };
        const auto count = static_cast<std::size_t>(std::count_if(leaves.begin(), leaves.end(), split));
        if (count > budget.limits.max_certificate_pieces - leaves.size() || count > 1'000'000 - leaves.size())
            return patches;
        std::vector<Leaf> next;
        next.reserve(leaves.size() + count);
        for (auto &leaf : leaves) {
            if (!split(leaf)) {
                next.push_back(std::move(leaf));
                continue;
            }
            budget.visit();
            auto [left, right] = detail::halves(std::move(leaf.curve));
            const auto depth = static_cast<std::uint8_t>(leaf.depth + 1);
            next.push_back({std::move(left), leaf.channel, depth});
            next.push_back({std::move(right), leaf.channel, depth});
        }
        leaves = std::move(next);
    }
}

struct Correction {
    const Patch *patch;
    Point sample;
};

// Sweep interior probes in height order. A chord can contribute only
// while its half-open vertical interval contains the probe.
void correct(const std::vector<Patch> &patches, const std::vector<Edge> &edges, bool clipped,
             ink::Partition &partition, const ComparisonBudget &budget) {
    std::vector<Correction> queries;
    for (const auto &p : patches) {
        if (!p.isolated)
            continue;
        Point q;
        for (const auto &v : p.hull) {
            q.x += v.x;
            q.y += v.y;
        }
        q.x /= p.hull.size();
        q.y /= p.hull.size();
        queries.push_back({&p, std::move(q)});
    }
    std::sort(queries.begin(), queries.end(),
              [](const Correction &a, const Correction &b) { return a.sample.y < b.sample.y; });
    std::vector<const Edge *> order, active;
    for (const auto &e : edges)
        if (e.a.y != e.b.y)
            order.push_back(&e);
    const auto bottom = [](const Edge *e) -> const Rational & { return std::min(e->a.y, e->b.y); };
    std::sort(order.begin(), order.end(), [&](auto a, auto b) { return bottom(a) < bottom(b); });
    auto it = order.begin();
    for (const auto &[p, q] : queries) {
        while (it != order.end() && bottom(*it) <= q.y)
            active.push_back(*it++);
        std::erase_if(active, [&](const Edge *e) { return std::max(e->a.y, e->b.y) <= q.y; });
        Winding winding;
        for (auto edge : active) {
            budget.visit();
            const auto &[a, b, count] = *edge;
            const bool upward = a.y < b.y;
            const auto side = turn(a, b, q);
            if ((upward && side > 0) || (!upward && side < 0))
                winding.add(count, upward ? 1 : -1);
        }
        // The polygon winding is constant inside this open hull.
        // Move exactly the lens area to the face with the new winding.
        const auto from = ink::face(winding, clipped);
        winding.add(p->count, p->integral > 0 ? 1 : -1);
        const auto to = ink::face(winding, clipped);
        if (from != to) {
            if (from)
                partition[from] = budget.bounded(partition[from] - abs(p->integral));
            if (to)
                partition[to] = budget.bounded(partition[to] + abs(p->integral));
        }
    }
}

void integrate(const std::vector<Patch> &patches, InkCertificate &proof, const ComparisonBudget &budget) {
    bool same = true, reversed = true;
    std::vector<Edge> edges;
    for (const auto &p : patches) {
        if (!p.active())
            continue;
        edges.push_back({p.curve.front(), p.curve.back(), p.count});
        same &= p.count.a == p.count.b;
        reversed &= p.count.a == -p.count.b;
        if (!p.isolated) {
            if (p.count.a)
                proof.left_error = budget.bounded(proof.left_error + p.error);
            if (p.count.b)
                proof.right_error = budget.bounded(proof.right_error + p.error);
            proof.joint_error = budget.bounded(proof.joint_error + p.error);
        }
    }
    proof.same_chain = same || reversed;
    const bool clipped = proof.window.has_value();
    auto partition = ink::sweep(edges, clipped, budget);
    correct(patches, edges, clipped, partition, budget);
    for (const auto &value : partition)
        if (value < 0)
            throw std::logic_error("Negative ink partition");
    proof.removed = std::move(partition[1]);
    proof.added = std::move(partition[2]);
    proof.shared = std::move(partition[3]);
}

void append(std::vector<Leaf> &leaves, const Outline &outline, unsigned channel, const Rational &scale,
            const ComparisonBudget &budget) {
    for (const auto &contour : outline.contours)
        for (auto s : contour) {
            if (s.size() == 3) {
                Point a{(s[0].x + 2 * s[1].x) / 3, (s[0].y + 2 * s[1].y) / 3};
                Point b{(s[2].x + 2 * s[1].x) / 3, (s[2].y + 2 * s[1].y) / 3};
                s = {s[0], std::move(a), std::move(b), s[2]};
            }
            for (auto &p : s) {
                p.x = budget.bounded(p.x * scale);
                p.y = budget.bounded(p.y * scale);
            }
            leaves.push_back({std::move(s), channel});
        }
}

} // namespace

InkResult compare_ink(const Outline &left, const Outline &right, const InkOptions &options,
                      const ComparisonLimits &limits, std::stop_token stop) {
    InkResult result;
    ComparisonBudget budget{limits, stop, result.stats};
    try {
        budget.visit();
        if (options.max_depth > 40 || options.max_area_width < 0)
            return result;
        if (left.frame != right.frame)
            throw InkStatus::incompatible_frame;
        if (left.frame.size() > 4096 || detail::bit_size(options.max_area_width) > limits.max_coordinate_bits)
            throw InkStatus::limit;
        if (options.window) {
            const auto &[x, y, r, t] = *options.window;
            for (const auto *v : {&x, &y, &r, &t})
                if (detail::bit_size(*v) > limits.max_coordinate_bits)
                    throw InkStatus::limit;
            if (x >= r || y >= t)
                return result;
        }
        result.stats.left_segments = budget.validate_input(left);
        result.stats.right_segments = budget.validate_input(right);
        const auto cap = std::min<std::size_t>(limits.max_certificate_pieces, 1'000'000);
        if (result.stats.left_segments > cap || result.stats.right_segments > cap - result.stats.left_segments)
            throw InkStatus::limit;
        std::vector<Leaf> leaves;
        append(leaves, left, 0, 1, budget);
        append(leaves, right, 1, Rational(left.units_per_em, right.units_per_em), budget);
        const auto patches = refine(leaves, options, budget);
        InkCertificate proof;
        proof.window = options.window;
        for (const auto &leaf : leaves)
            proof.depths.push_back(leaf.depth);
        result.stats.certificate_pieces = leaves.size();
        integrate(patches, proof, budget);
        proof.left_sha256 = verification::canonical_outline_hash(left);
        proof.right_sha256 = verification::canonical_outline_hash(right);
        budget.visit(0);
        result.target_met = 2 * proof.joint_error <= options.max_area_width;
        result.certificate.emplace(std::move(proof));
        result.status = InkStatus::bounded;
    } catch (InkStatus status) {
        result.status = status;
    } catch (StopReason reason) {
        if (reason == StopReason::cancelled)
            result.status = InkStatus::cancelled;
        else if (reason != StopReason::invalid_outline)
            result.status = InkStatus::limit;
    }
    return result;
}

} // namespace glyphometry
