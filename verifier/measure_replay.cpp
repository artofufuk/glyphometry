#include "measure_wire.hpp"

#include <algorithm>

namespace glyphometry::verification::internal {
namespace {
struct Rect {
    Point lo, hi;
};
struct Arc {
    Point start, end;
    Rect hull_box;
    bool straight;
};

void include(Rect &r, const Point &p) {
    r.lo = {std::min(r.lo.x, p.x), std::min(r.lo.y, p.y)};
    r.hi = {std::max(r.hi.x, p.x), std::max(r.hi.y, p.y)};
}

bool small_coordinate(const Rational &q) {
    return (abs(numerator(q)) >> 128) == 0 && (denominator(q) >> 128) == 0;
}

// Bernstein blossom directly on [k/N,(k+1)/N]. The j-th new coefficient
// uses degree-j copies of k/N and j copies of (k+1)/N as blossom arguments.
Point coefficient(const Segment &s, unsigned k, unsigned n, unsigned j) {
    const auto degree = static_cast<unsigned>(s.size() - 1);
    std::array<int, 4> weights{1, 0, 0, 0};
    int denom = 1;
    for (unsigned i = 0; i < degree; ++i) {
        int v = static_cast<int>(k + (i < j));
        for (unsigned l = i + 1; l > 0; --l)
            weights[l] = (int(n) - v) * weights[l] + v * weights[l - 1];
        weights[0] *= int(n) - v;
        denom *= int(n);
    }
    Point result;
    for (unsigned i = 0; i <= degree; ++i) {
        result.x += weights[i] * s[i].x;
        result.y += weights[i] * s[i].y;
    }
    return {result.x / denom, result.y / denom};
}

struct InputCurves {
    std::array<std::vector<Arc>, 2> arcs;
    std::optional<Rect> root;
    std::size_t segment_count{}, piece_count{};

    void load(unsigned side, const Outline &outline, unsigned curve_depth, Budget &budget) {
        for (const auto &c : outline.contours) {
            need(!c.empty() && c.size() <= 4096 - segment_count, "measurement contour/segment budget");
            segment_count += c.size();
            for (const auto &s : c) {
                need(s.size() >= 2 && s.size() <= 4, "measurement degree");
                for (const auto &p : s) {
                    need(small_coordinate(p.x) && small_coordinate(p.y), "measurement coordinate budget");
                    if (!root)
                        root = Rect{p, p};
                    include(*root, p);
                }
            }
            for (std::size_t j = 0; j < c.size(); ++j) {
                budget.poll();
                const auto &s = c[j];
                need(s.back() == c[(j + 1) % c.size()].front(), "nonclosed measurement path");
                unsigned n = s.size() == 2 ? 1u : 1u << curve_depth;
                piece_count += n;
                need(piece_count <= std::min<std::size_t>(16384, budget.limits.pieces),
                     "measurement piece budget");
                for (unsigned k = 0; k < n; ++k) {
                    Point first = coefficient(s, k, n, 0), last = first;
                    Rect box{first, first};
                    for (unsigned h = 1; h < s.size(); ++h) {
                        last = coefficient(s, k, n, h);
                        include(box, last);
                    }
                    arcs[side].push_back({first, last, box, s.size() == 2});
                }
            }
        }
    }
};

// Clip the finite chord in parameter space. Its middle clipped point lies in
// the open cell iff any point of the chord lies in the open cell.
bool line_enters(const Arc &a, const Rect &r) {
    Rational lo = 0, hi = 1;
    auto clip = [&](const Rational &p, const Rational &q, const Rational &low, const Rational &high) {
        if (p == q)
            return low < p && p < high;
        Rational u = (low - p) / (q - p), v = (high - p) / (q - p);
        if (u > v)
            std::swap(u, v);
        lo = std::max(lo, u);
        hi = std::min(hi, v);
        return lo <= hi;
    };
    if (!clip(a.start.x, a.end.x, r.lo.x, r.hi.x) || !clip(a.start.y, a.end.y, r.lo.y, r.hi.y))
        return false;
    Rational mid = (lo + hi) / 2;
    Rational x = a.start.x + mid * (a.end.x - a.start.x), y = a.start.y + mid * (a.end.y - a.start.y);
    return r.lo.x < x && x < r.hi.x && r.lo.y < y && y < r.hi.y;
}

bool certify_label(const std::vector<Arc> &arcs, const Rect &r, const Point &sample, unsigned label,
                   std::size_t &work, Budget &budget) {
    need(arcs.size() <= 4'000'000 - work, "measurement replay work budget");
    work += arcs.size();
    int crossings = 0;
    std::size_t index = 0;
    for (const auto &arc : arcs) {
        if ((index++ & 127u) == 0)
            budget.poll();
        const auto &h = arc.hull_box;
        if (h.hi.x > r.lo.x && h.lo.x < r.hi.x && h.hi.y > r.lo.y && h.lo.y < r.hi.y &&
            (!arc.straight || line_enters(arc, r)))
            return false;
        const auto &a = arc.start;
        const auto &b = arc.end;
        if ((a.x <= sample.x && sample.x < b.x) || (b.x <= sample.x && sample.x < a.x)) {
            Rational y = a.y + (b.y - a.y) * (sample.x - a.x) / (b.x - a.x);
            if (y > sample.y)
                crossings += a.x < b.x ? 1 : -1;
        }
    }
    need(bool(crossings) == bool(label), "wrong measurement winding");
    return true;
}

void integrate(RegionMeasures &m, bool full, const Rect &r, MomentRule rule) {
    Rational s = (r.hi.x - r.lo.x) * (r.hi.y - r.lo.y);
    m.area.upper += s;
    if (full)
        m.area.lower += s;
    auto axis = [&](MeasureInterval &target, const Rational &lo, const Rational &hi,
                    const Rational &cross_span) {
        if (full) {
            const Rational integral = s * (lo + hi) / 2;
            target.lower += integral;
            target.upper += integral;
        } else if (rule == MomentRule::cell_extrema) {
            target.lower += s * std::min(Rational(0), lo);
            target.upper += s * std::max(Rational(0), hi);
        } else {
            // For any subset of the cell, its first moment lies between the
            // integrals of the negative and positive parts. Recover both
            // from the signed integral and the integral of |coordinate|.
            const Rational integral = s * (lo + hi) / 2;
            const Rational absolute = cross_span * (hi * abs(hi) - lo * abs(lo)) / 2;
            target.lower += (integral - absolute) / 2;
            target.upper += (integral + absolute) / 2;
        }
    };
    axis(m.moment_x, r.lo.x, r.hi.x, r.hi.y - r.lo.y);
    axis(m.moment_y, r.lo.y, r.hi.y, r.hi.x - r.lo.x);
}

struct Replay {
    const InputCurves &inputs;
    std::string_view tree;
    unsigned max_depth;
    MomentRule rule;
    Budget &budget;
    std::array<RegionMeasures, 7> results{};
    std::size_t pos = 0, work = 0;
    using Pair = std::array<unsigned, 2>;
    std::vector<Pair> common{};

    // If every leaf in a subtree makes the same claim for one operand, try
    // proving that claim once for its parent before checking descendants.
    Pair read_tree(unsigned level) {
        budget.visit();
        need(pos < tree.size(), "missing measurement cell");
        auto index = pos++;
        char c = tree[index];
        if (c != '#') {
            need(c >= '0' && c <= '8', "invalid measurement cell");
            unsigned code = static_cast<unsigned>(c - '0');
            return common[index] = {code / 3, code % 3};
        }
        need(level < max_depth, "excess measurement depth");
        auto pair = read_tree(level + 1);
        for (unsigned j = 1; j < 4; ++j) {
            auto child = read_tree(level + 1);
            for (unsigned k = 0; k < 2; ++k)
                if (child[k] != pair[k])
                    pair[k] = 2;
        }
        return common[index] = pair;
    }

    void node(const Rect &box, Pair known) {
        budget.poll();
        const auto pair = common[pos];
        const bool split = tree[pos++] == '#';
        Point mid{(box.lo.x + box.hi.x) / 2, (box.lo.y + box.hi.y) / 2};
        for (unsigned side = 0; side < 2; ++side) {
            if (known[side] == 2 && pair[side] != 2) {
                if (certify_label(inputs.arcs[side], box, mid, pair[side], work, budget))
                    known[side] = pair[side];
                else
                    need(split, "uncertified definite cell");
            }
        }
        if (split) {
            for (unsigned quadrant = 0; quadrant != 4; ++quadrant) {
                bool east = quadrant & 1, north = quadrant & 2;
                node({{east ? mid.x : box.lo.x, north ? mid.y : box.lo.y},
                      {east ? box.hi.x : mid.x, north ? box.hi.y : mid.y}},
                     known);
            }
            return;
        }
        auto [a, b] = pair;
        constexpr unsigned masks[]{12, 10, 14, 8, 2, 4, 6};
        unsigned possibilities = (a == 2 ? 15u : a ? 12u : 3u) & (b == 2 ? 15u : b ? 10u : 5u);
        for (unsigned op = 0; op < 7; ++op)
            if (possibilities & masks[op])
                integrate(results[op], (possibilities & ~masks[op]) == 0, box, rule);
    }
};
} // namespace

std::array<RegionMeasures, 7> replay_measure_tree(const Outline &a, const Outline &b, unsigned curve_depth,
                                                  unsigned max_depth, const json::value &claimed_box,
                                                  std::string_view tree, MomentRule rule, Budget &budget) {
    need(a.frame == b.frame && !a.frame.empty() && a.units_per_em == b.units_per_em && a.units_per_em,
         "measurement frame mismatch");
    InputCurves geometry;
    geometry.load(0, a, curve_depth, budget);
    geometry.load(1, b, curve_depth, budget);
    Rect root = geometry.root.value_or(Rect{{0, 0}, {1, 1}});
    if (root.hi.x == root.lo.x)
        ++root.hi.x;
    if (root.hi.y == root.lo.y)
        ++root.hi.y;
    need(claimed_box == json::array{root.lo.x.str(), root.lo.y.str(), root.hi.x.str(), root.hi.y.str()},
         "measurement root extent");
    Replay replay{geometry, tree, max_depth, rule, budget};
    replay.common.resize(tree.size());
    replay.read_tree(0);
    need(replay.pos == tree.size(), "trailing measurement cells");
    replay.pos = 0;
    replay.node(root, {2, 2});
    for (auto &m : replay.results)
        if (m.area.lower > 0) {
            auto centroid = [&](const MeasureInterval &v, const Rational &lo, const Rational &hi) {
                MeasureInterval range{v.lower / (v.lower < 0 ? m.area.lower : m.area.upper),
                                      v.upper / (v.upper < 0 ? m.area.upper : m.area.lower)};
                if (rule == MomentRule::signed_integral) {
                    range.lower = std::max(range.lower, lo);
                    range.upper = std::min(range.upper, hi);
                }
                return range;
            };
            m.centroid_x = centroid(m.moment_x, root.lo.x, root.hi.x);
            m.centroid_y = centroid(m.moment_y, root.lo.y, root.hi.y);
        }
    return replay.results;
}
} // namespace glyphometry::verification::internal
