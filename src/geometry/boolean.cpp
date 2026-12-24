#include <glyphometry/glyph_math.hpp>
#include <glyphometry/measure.hpp>

#include "segment_math.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace glyphometry {

using namespace detail;

namespace {

struct Edge {
    Segment controls;
    Box box;
    int operand = 0;
    std::size_t contour = 0, index = 0, count = 0; // position in its contour

    // Whether another edge starts where this one ends.
    bool leads_to(const Edge &other) const {
        return operand == other.operand && contour == other.contour && (index + 1) % count == other.index;
    }
    // A parameter interval of width w moves a point by at most w times this.
    Rational reach() const {
        return std::max<Rational>(box.xmax - box.xmin, box.ymax - box.ymin) * static_cast<int>(controls.size() - 1);
    }
};

struct Cut {
    Rational t;
    std::size_t vertex;
};

// Points where pieces may meet, with union find to merge close ones.
class Vertices {
  public:
    std::size_t add(const Point &p, bool exact) {
        points_.push_back(p);
        exact_.push_back(exact);
        parent_.push_back(parent_.size());
        return parent_.size() - 1;
    }
    std::size_t find(std::size_t v) {
        while (parent_[v] != v)
            v = parent_[v] = parent_[parent_[v]];
        return v;
    }
    const Point &operator[](std::size_t v) const { return points_[v]; }

    void merge(const Rational &tolerance) {
        for (std::size_t u = 0; u < points_.size(); ++u)
            for (std::size_t w = u + 1; w < points_.size(); ++w)
                if (absolute(points_[u].x - points_[w].x) <= tolerance &&
                    absolute(points_[u].y - points_[w].y) <= tolerance)
                    join(u, w);
    }

  private:
    std::vector<Point> points_;
    std::vector<bool> exact_;
    std::vector<std::size_t> parent_;

    void join(std::size_t a, std::size_t b) {
        a = find(a);
        b = find(b);
        if (a == b)
            return;
        // Keep an exact point as the representative.
        if (exact_[b] && !exact_[a])
            std::swap(a, b);
        parent_[b] = a;
    }
};

// Part of an edge between two vertices.
struct Piece {
    Segment controls;
    std::size_t from, to;
    const Edge *edge;
    Rational t0, t1; // parameter range on the edge
    bool reversed = false;

    void reverse() {
        std::reverse(controls.begin(), controls.end());
        std::swap(from, to);
        reversed = !reversed;
    }
    // Whether another piece continues this one along the same edge.
    bool continues_on_edge(const Piece &next) const {
        return edge && edge == next.edge && reversed == next.reversed && (reversed ? next.t1 == t0 : t1 == next.t0);
    }
};

// Orders outgoing directions by the left turn they make from the incoming
// direction, largest first: straight back, left turns, straight on, right turns.
bool turns_more_left(const Point &in, const Point &a, const Point &b) {
    const auto rank = [&](const Point &d) {
        const Rational c = cross(in, d);
        if (c == 0)
            return dot(in, d) < 0 ? 0 : 2;
        return c > 0 ? 1 : 3;
    };
    const int ra = rank(a), rb = rank(b);
    if (ra != rb)
        return ra < rb;
    // Within one half plane the larger turn is the one clockwise of the other.
    return cross(a, b) < 0;
}

bool filled(BooleanOp op, bool binary, int wa, int wb) {
    const bool a = wa != 0, b = wb != 0;
    if (!binary)
        return a;
    switch (op) {
    case BooleanOp::unite: return a || b;
    case BooleanOp::intersect: return a && b;
    case BooleanOp::subtract: return a && !b;
    case BooleanOp::exclusive: return a != b;
    }
    return false;
}

class BooleanRun {
  public:
    BooleanRun(const Outline &a, const Outline *b, BooleanOp op, const Rational &tolerance)
        : a_(a), b_(b), op_(op), tolerance_(tolerance) {
        add_edges(a, 0);
        if (b)
            add_edges(*b, 1);
        cuts_.resize(edges_.size());
    }

    std::optional<Outline> run(Direction direction) {
        cut_at_nodes();
        cut_at_crossings();
        vertices_.merge(tolerance_);
        if (!select(split_edges()))
            return std::nullopt;
        return link(direction);
    }

  private:
    const Outline &a_, *b_;
    BooleanOp op_;
    Rational tolerance_;
    std::vector<Edge> edges_;
    std::vector<std::vector<Cut>> cuts_; // of each edge
    Vertices vertices_;
    std::vector<Piece> kept_;

    void add_edges(const Outline &outline, int operand) {
        for (std::size_t c = 0; c < outline.contours.size(); ++c) {
            const std::size_t first = edges_.size();
            for (const auto &s : outline.contours[c]) {
                require_segment(s);
                // A segment that stays on one point bounds nothing.
                if (!is_zero(start_direction(s)))
                    edges_.push_back({s, control_box(s), operand, c, edges_.size() - first, 0});
            }
            for (std::size_t i = first; i < edges_.size(); ++i)
                edges_[i].count = edges_.size() - first;
        }
    }

    void cut_at_nodes() {
        for (std::size_t first = 0; first < edges_.size(); first += edges_[first].count) {
            const std::size_t n = edges_[first].count;
            for (std::size_t i = 0; i < n; ++i) {
                const auto v = vertices_.add(edges_[first + i].controls.front(), true);
                cuts_[first + i].push_back({0, v});
                cuts_[first + (i + n - 1) % n].push_back({1, v});
            }
        }
    }

    void cut_at_crossings() {
        for (std::size_t i = 0; i < edges_.size(); ++i)
            for (std::size_t j = i + 1; j < edges_.size(); ++j) {
                const auto &a = edges_[i], &b = edges_[j];
                if (!boxes_meet(a.box, b.box))
                    continue;
                // Place the points within a quarter of the tolerance.
                const Rational width = tolerance_ / (4 * std::max<Rational>(1, std::max(a.reach(), b.reach())));
                for (const auto &x : intersections(a.controls, b.controls, width).points) {
                    // The node shared by neighbours is already a vertex.
                    if ((a.leads_to(b) && x.exact && x.ta_lower == 1 && x.tb_lower == 0) ||
                        (b.leads_to(a) && x.exact && x.ta_lower == 0 && x.tb_lower == 1))
                        continue;
                    const auto v = vertices_.add(midpoint(x.lower, x.upper), x.exact);
                    cuts_[i].push_back({(x.ta_lower + x.ta_upper) / 2, v});
                    cuts_[j].push_back({(x.tb_lower + x.tb_upper) / 2, v});
                }
            }
    }

    // Splits every edge at its cuts and snaps the ends onto their vertices.
    std::vector<Piece> split_edges() {
        std::vector<Piece> pieces;
        for (std::size_t i = 0; i < edges_.size(); ++i) {
            auto &cuts = cuts_[i];
            std::sort(cuts.begin(), cuts.end(), [](const Cut &x, const Cut &y) { return x.t < y.t; });
            for (std::size_t k = 0; k + 1 < cuts.size(); ++k) {
                if (cuts[k].t == cuts[k + 1].t)
                    continue;
                const auto from = vertices_.find(cuts[k].vertex), to = vertices_.find(cuts[k + 1].vertex);
                auto s = subsegment(edges_[i].controls, cuts[k].t, cuts[k + 1].t);
                s.front() = vertices_[from];
                s.back() = vertices_[to];
                if (from == to && within_tolerance(s))
                    continue; // a sliver between merged points
                pieces.push_back({std::move(s), from, to, &edges_[i], cuts[k].t, cuts[k + 1].t});
            }
        }
        return pieces;
    }

    bool within_tolerance(const Segment &s) const {
        return std::all_of(s.begin(), s.end(), [&](const Point &p) {
            return absolute(p.x - s[0].x) <= tolerance_ && absolute(p.y - s[0].y) <= tolerance_;
        });
    }

    std::optional<bool> filled_at(const Point &p) const {
        const auto a = winding_at(a_, p);
        const auto b = b_ ? winding_at(*b_, p) : std::optional(0);
        if (!a || !b)
            return std::nullopt;
        return filled(op_, b_ != nullptr, *a, *b);
    }

    struct Sides {
        bool left, right;
    };

    // The fill on both sides of a piece, sampled beside its middle on the
    // original curve, which snapping has not moved, and in the original inputs.
    std::optional<Sides> sides(const Point &middle, const Point &direction) const {
        const Rational size = std::max(absolute(direction.x), absolute(direction.y));
        Rational step = tolerance_ / (64 * size);
        for (int attempt = 0; attempt < 16; ++attempt, step /= 8) {
            const Point aside{-direction.y * step, direction.x * step};
            const auto left = filled_at(plus(middle, aside)), right = filled_at(minus(middle, aside));
            if (left && right)
                return Sides{*left, *right};
        }
        return std::nullopt;
    }

    // Keeps the pieces with the fill on one side only and turns them so that it
    // is on their left. Returns false when a side cannot be decided.
    bool select(std::vector<Piece> pieces) {
        for (auto &p : pieces) {
            const Rational t = (p.t0 + p.t1) / 2;
            Point direction = tangent(p.edge->controls, t);
            if (is_zero(direction))
                direction = minus(p.controls.back(), p.controls.front());
            if (is_zero(direction))
                continue;
            const auto fill = sides(evaluate(p.edge->controls, t), direction);
            if (!fill)
                return false;
            if (fill->left == fill->right)
                continue;
            if (fill->right)
                p.reverse();
            // A piece shared by two inputs appears twice; keep one copy.
            if (std::none_of(kept_.begin(), kept_.end(), [&](const Piece &q) { return q.controls == p.controls; }))
                kept_.push_back(std::move(p));
        }
        return true;
    }

    // Links the pieces into closed contours, turning as far left as possible
    // at vertices where several pieces leave.
    std::optional<Outline> link(Direction direction) const {
        std::multimap<std::size_t, std::size_t> leaving;
        for (std::size_t k = 0; k < kept_.size(); ++k)
            leaving.insert({kept_[k].from, k});
        std::vector<bool> used(kept_.size(), false);
        const auto next_after = [&](std::size_t k) {
            const Point in = end_direction(kept_[k].controls);
            std::optional<std::size_t> next;
            for (auto [it, end] = leaving.equal_range(kept_[k].to); it != end; ++it)
                if (const auto c = it->second;
                    !used[c] && (!next || turns_more_left(in, start_direction(kept_[c].controls),
                                                          start_direction(kept_[*next].controls))))
                    next = c;
            return next;
        };

        Outline result;
        result.units_per_em = a_.units_per_em;
        result.frame = a_.frame;
        for (std::size_t start = 0; start < kept_.size(); ++start) {
            if (used[start])
                continue;
            std::vector<Piece> chain;
            for (std::size_t k = start;;) {
                used[k] = true;
                chain.push_back(kept_[k]);
                if (kept_[k].to == kept_[start].from)
                    break;
                const auto next = next_after(k);
                if (!next)
                    return std::nullopt;
                k = *next;
            }
            auto contour = merged(chain);
            result.contours.push_back(direction == Direction::postscript ? std::move(contour) : reversed(contour));
        }
        return result;
    }

    // Undoes needless splits: neighbouring pieces of one edge become one
    // subsegment again, and collinear lines in the same direction merge.
    static Contour merged(const std::vector<Piece> &chain) {
        const auto joinable = [](const Piece &x, const Piece &y) {
            return x.continues_on_edge(y) || continues_line(x.controls, y.controls);
        };
        const auto join = [](const Piece &x, const Piece &y) {
            Piece r = x;
            if (x.continues_on_edge(y)) {
                (x.reversed ? r.t0 : r.t1) = x.reversed ? y.t0 : y.t1;
                r.controls = subsegment(x.edge->controls, r.t0, r.t1);
                if (x.reversed)
                    std::reverse(r.controls.begin(), r.controls.end());
            } else {
                r.edge = nullptr; // a merged line belongs to no single edge
                r.controls = {x.controls.front(), y.controls.back()};
            }
            r.controls.front() = x.controls.front();
            r.controls.back() = y.controls.back();
            return r;
        };
        std::vector<Piece> runs;
        for (const auto &piece : chain) {
            if (!runs.empty() && joinable(runs.back(), piece))
                runs.back() = join(runs.back(), piece);
            else
                runs.push_back(piece);
        }
        while (runs.size() > 2 && joinable(runs.back(), runs.front())) {
            runs.front() = join(runs.back(), runs.front());
            runs.pop_back();
        }
        Contour contour;
        for (auto &piece : runs)
            contour.push_back(std::move(piece.controls));
        return contour;
    }
};

void require_tolerance(const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Boolean tolerance must be positive");
}

} // namespace

std::optional<Outline> remove_overlaps(const Outline &outline, Direction direction, const Rational &tolerance) {
    require_tolerance(tolerance);
    return BooleanRun(outline, nullptr, BooleanOp::unite, tolerance).run(direction);
}

std::optional<Outline> combine(const Outline &a, const Outline &b, BooleanOp op, Direction direction,
                               const Rational &tolerance) {
    require_tolerance(tolerance);
    return BooleanRun(a, &b, op, tolerance).run(direction);
}

std::optional<OverlapMetrics> overlap_metrics(const Outline &a, const Outline &b,
                                              const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Tolerance must be positive");

    if (a.units_per_em != b.units_per_em || a.frame != b.frame ||
        !a.units_per_em || a.frame.empty())
        return std::nullopt;
    const auto left = fill_moments(a);
    const auto right = fill_moments(b);
    if (left.stop != FillStop::complete || right.stop != FillStop::complete)
        return std::nullopt;

    OverlapMetrics m;
    m.area_a = left.moments.area;
    m.area_b = right.moments.area;
    if (m.area_a > 0 && m.area_b > 0) {
        const auto intersection = combine(a, b, BooleanOp::intersect, Direction::truetype, tolerance);
        if (!intersection)
            return std::nullopt;
        const auto fill = fill_moments(*intersection);
        if (fill.stop != FillStop::complete || fill.moments.area > std::min(m.area_a, m.area_b))
            return std::nullopt;
        m.intersection_area = fill.moments.area;
    }
    const Rational sum = m.area_a + m.area_b;
    m.union_area = sum - m.intersection_area;
    m.symmetric_difference_area = m.union_area - m.intersection_area;
    // Divide before narrowing. Both areas may exceed the double range.
    m.iou = m.union_area == 0 ? 1.0 : (m.intersection_area / m.union_area).convert_to<double>();
    m.dice = sum == 0 ? 1.0 : (2 * m.intersection_area / sum).convert_to<double>();
    return m;
}

} // namespace glyphometry
