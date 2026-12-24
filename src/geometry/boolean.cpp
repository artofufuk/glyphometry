#include <glyphometry/glyph_math.hpp>
#include <glyphometry/measure.hpp>

#include <algorithm>
#include <map>
#include <numeric>
#include <stdexcept>

namespace glyphometry {
namespace {

Point minus(const Point &a, const Point &b) { return {a.x - b.x, a.y - b.y}; }
Rational cross(const Point &a, const Point &b) { return a.x * b.y - a.y * b.x; }
Rational dot(const Point &a, const Point &b) { return a.x * b.x + a.y * b.y; }
Rational absolute(const Rational &v) { return v < 0 ? -v : v; }

struct Edge {
    Segment controls;
    int operand = 0;
    std::size_t contour = 0, index = 0, count = 0; // position in its contour
};

struct Cut {
    Rational t;
    std::size_t vertex;
};

// Union find over vertices.
struct Vertices {
    std::vector<Point> point;
    std::vector<bool> exact;
    std::vector<std::size_t> parent;

    std::size_t add(const Point &p, bool is_exact) {
        point.push_back(p);
        exact.push_back(is_exact);
        parent.push_back(parent.size());
        return parent.size() - 1;
    }
    std::size_t find(std::size_t v) {
        while (parent[v] != v)
            v = parent[v] = parent[parent[v]];
        return v;
    }
    void join(std::size_t a, std::size_t b) {
        a = find(a);
        b = find(b);
        if (a == b)
            return;
        // Keep an exact point as the representative.
        if (exact[b] && !exact[a])
            std::swap(a, b);
        parent[b] = a;
    }
};

// Direction leaving a piece at its start, or arriving at its end.
Point start_direction(const Segment &s) {
    for (std::size_t k = 1; k < s.size(); ++k)
        if (s[k] != s.front())
            return minus(s[k], s.front());
    return {};
}
Point end_direction(const Segment &s) {
    for (std::size_t k = s.size() - 1; k-- > 0;)
        if (s[k] != s.back())
            return minus(s.back(), s[k]);
    return {};
}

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

std::optional<Outline> run(const Outline &a, const Outline *b, BooleanOp op, Direction direction,
                           const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Boolean tolerance must be positive");
    std::vector<Edge> edges;
    const auto collect = [&](const Outline &o, int operand) {
        for (std::size_t c = 0; c < o.contours.size(); ++c) {
            const std::size_t first = edges.size();
            for (const auto &s : o.contours[c]) {
                if (s.size() < 2 || s.size() > 4)
                    throw std::invalid_argument("Expected a line, quadratic or cubic segment");
                // A segment that stays on one point bounds nothing.
                if (std::all_of(s.begin(), s.end(), [&](const Point &p) { return p == s.front(); }))
                    continue;
                edges.push_back({s, operand, c, edges.size() - first, 0});
            }
            for (std::size_t i = first; i < edges.size(); ++i)
                edges[i].count = edges.size() - first;
        }
    };
    collect(a, 0);
    if (b)
        collect(*b, 1);

    // Vertices: the start node of every segment, then intersection points.
    Vertices vertices;
    std::vector<std::vector<Cut>> cuts(edges.size());
    {
        std::size_t first = 0;
        while (first < edges.size()) {
            const std::size_t n = edges[first].count;
            for (std::size_t i = 0; i < n; ++i) {
                const auto v = vertices.add(edges[first + i].controls.front(), true);
                cuts[first + i].push_back({0, v});
                cuts[first + (i + n - 1) % n].push_back({1, v});
            }
            first += n;
        }
    }
    const auto box = [](const Segment &s) {
        std::array<Rational, 4> r{s[0].x, s[0].y, s[0].x, s[0].y};
        for (const auto &p : s) {
            r[0] = std::min(r[0], p.x);
            r[1] = std::min(r[1], p.y);
            r[2] = std::max(r[2], p.x);
            r[3] = std::max(r[3], p.y);
        }
        return r;
    };
    std::vector<std::array<Rational, 4>> boxes;
    for (const auto &e : edges)
        boxes.push_back(box(e.controls));
    // A parameter interval of width w moves the point by at most w times the
    // degree times the extent of the controls.
    const auto speed = [&](std::size_t i) -> Rational {
        const auto &r = boxes[i];
        return std::max<Rational>(r[2] - r[0], r[3] - r[1]) * static_cast<int>(edges[i].controls.size() - 1);
    };
    for (std::size_t i = 0; i < edges.size(); ++i)
        for (std::size_t j = i + 1; j < edges.size(); ++j) {
            const auto &bi = boxes[i], &bj = boxes[j];
            if (bi[2] < bj[0] || bj[2] < bi[0] || bi[3] < bj[1] || bj[3] < bi[1])
                continue;
            const Rational width = tolerance / (4 * std::max<Rational>(1, std::max(speed(i), speed(j))));
            const bool same = edges[i].operand == edges[j].operand && edges[i].contour == edges[j].contour;
            const std::size_t n = edges[i].count;
            const bool next = same && (edges[i].index + 1) % n == edges[j].index;
            const bool prev = same && (edges[j].index + 1) % n == edges[i].index;
            for (const auto &x : intersections(edges[i].controls, edges[j].controls, width).points) {
                // The node shared by neighbours is already a vertex.
                if ((next && x.exact && x.ta_lower == 1 && x.tb_lower == 0) ||
                    (prev && x.exact && x.ta_lower == 0 && x.tb_lower == 1))
                    continue;
                const Point mid{(x.lower.x + x.upper.x) / 2, (x.lower.y + x.upper.y) / 2};
                const auto v = vertices.add(mid, x.exact);
                cuts[i].push_back({(x.ta_lower + x.ta_upper) / 2, v});
                cuts[j].push_back({(x.tb_lower + x.tb_upper) / 2, v});
            }
        }
    // Merge vertices closer than the tolerance.
    for (std::size_t u = 0; u < vertices.point.size(); ++u)
        for (std::size_t w = u + 1; w < vertices.point.size(); ++w) {
            const auto &p = vertices.point[u], &q = vertices.point[w];
            if (absolute(p.x - q.x) <= tolerance && absolute(p.y - q.y) <= tolerance)
                vertices.join(u, w);
        }

    // Split every edge at its cuts and snap the piece ends onto their vertices.
    struct Piece {
        Segment controls;
        std::size_t from, to;
        const Edge *edge;
        Rational t0, t1; // parameter range on the original edge
        bool reversed = false;
    };
    std::vector<Piece> pieces;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        auto &c = cuts[i];
        std::sort(c.begin(), c.end(), [](const Cut &x, const Cut &y) { return x.t < y.t; });
        for (std::size_t k = 0; k + 1 < c.size(); ++k) {
            const auto from = vertices.find(c[k].vertex), to = vertices.find(c[k + 1].vertex);
            if (c[k].t == c[k + 1].t)
                continue;
            Segment s = subsegment(edges[i].controls, c[k].t, c[k + 1].t);
            s.front() = vertices.point[from];
            s.back() = vertices.point[to];
            if (from == to && std::all_of(s.begin(), s.end(), [&](const Point &p) {
                    return absolute(p.x - s[0].x) <= tolerance && absolute(p.y - s[0].y) <= tolerance;
                }))
                continue; // a sliver between merged points
            pieces.push_back({std::move(s), from, to, &edges[i], c[k].t, c[k + 1].t});
        }
    }

    // Keep pieces with the fill on exactly one side, oriented with the fill on
    // the left. Sample beside the middle of each piece on the original curve,
    // which snapping has not moved, and in the original inputs.
    const auto winding = [&](const Outline &o, const Point &p) { return winding_at(o, p); };
    std::vector<Piece> kept;
    for (auto &p : pieces) {
        const Rational tm = (p.t0 + p.t1) / 2;
        const Point m = evaluate(p.edge->controls, tm);
        Point d = tangent(p.edge->controls, tm);
        if (d.x == 0 && d.y == 0)
            d = minus(p.controls.back(), p.controls.front());
        if (d.x == 0 && d.y == 0)
            continue;
        const Rational size = std::max(absolute(d.x), absolute(d.y));
        Rational eps = tolerance / (64 * size);
        std::optional<bool> left, right;
        for (int attempt = 0; attempt < 16 && (!left || !right); ++attempt, eps /= 8) {
            const Point l{m.x - d.y * eps, m.y + d.x * eps}, r{m.x + d.y * eps, m.y - d.x * eps};
            const auto la = winding(a, l), ra = winding(a, r);
            std::optional<int> lb = 0, rb = 0;
            if (b) {
                lb = winding(*b, l);
                rb = winding(*b, r);
            }
            if (la && ra && lb && rb) {
                left = filled(op, b != nullptr, *la, *lb);
                right = filled(op, b != nullptr, *ra, *rb);
            }
        }
        if (!left || !right)
            return std::nullopt;
        if (*left == *right)
            continue;
        if (*right) {
            std::reverse(p.controls.begin(), p.controls.end());
            std::swap(p.from, p.to);
            p.reversed = true;
        }
        // A piece shared by two inputs appears twice; keep one copy.
        if (std::any_of(kept.begin(), kept.end(), [&](const Piece &q) { return q.controls == p.controls; }))
            continue;
        kept.push_back(std::move(p));
    }

    // Link the pieces into closed contours, turning as far left as possible
    // at vertices where several kept pieces leave.
    std::multimap<std::size_t, std::size_t> leaving;
    for (std::size_t k = 0; k < kept.size(); ++k)
        leaving.insert({kept[k].from, k});
    std::vector<bool> used(kept.size(), false);

    // Undo needless splits: neighbouring pieces of one original edge become
    // one subsegment again, and collinear lines in the same direction merge.
    const auto simplify = [&](const std::vector<std::size_t> &chain) {
        struct Run {
            Segment controls;
            const Edge *edge;
            Rational t0, t1;
            bool reversed;
        };
        std::vector<Run> runs;
        const auto joinable = [](const Run &x, const Run &y) {
            if (x.edge && x.edge == y.edge && x.reversed == y.reversed && (x.reversed ? y.t1 == x.t0 : x.t1 == y.t0))
                return true;
            if (x.controls.size() == 2 && y.controls.size() == 2) {
                const Point u = minus(x.controls[1], x.controls[0]), v = minus(y.controls[1], y.controls[0]);
                return cross(u, v) == 0 && dot(u, v) > 0;
            }
            return false;
        };
        const auto join = [](const Run &x, const Run &y) {
            Run r{{}, x.edge, 0, 0, x.reversed};
            if (x.edge && x.edge == y.edge && x.reversed == y.reversed && (x.reversed ? y.t1 == x.t0 : x.t1 == y.t0)) {
                r.t0 = x.reversed ? y.t0 : x.t0;
                r.t1 = x.reversed ? x.t1 : y.t1;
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
        for (const auto k : chain) {
            Run r{kept[k].controls, kept[k].edge, kept[k].t0, kept[k].t1, kept[k].reversed};
            if (!runs.empty() && joinable(runs.back(), r))
                runs.back() = join(runs.back(), r);
            else
                runs.push_back(std::move(r));
        }
        while (runs.size() > 2 && joinable(runs.back(), runs.front())) {
            runs.front() = join(runs.back(), runs.front());
            runs.pop_back();
        }
        Contour c;
        for (auto &r : runs)
            c.push_back(std::move(r.controls));
        return c;
    };
    Outline result;
    result.units_per_em = a.units_per_em;
    result.frame = a.frame;
    for (std::size_t start = 0; start < kept.size(); ++start) {
        if (used[start])
            continue;
        std::vector<std::size_t> chain;
        std::size_t k = start;
        for (;;) {
            used[k] = true;
            chain.push_back(k);
            const std::size_t at = kept[k].to;
            if (at == kept[start].from)
                break;
            const Point in = end_direction(kept[k].controls);
            std::optional<std::size_t> next;
            for (auto [it, end] = leaving.equal_range(at); it != end; ++it) {
                const auto c = it->second;
                if (used[c])
                    continue;
                if (!next || turns_more_left(in, start_direction(kept[c].controls), start_direction(kept[*next].controls)))
                    next = c;
            }
            if (!next)
                return std::nullopt;
            k = *next;
        }
        const auto contour = simplify(chain);
        result.contours.push_back(direction == Direction::postscript ? contour : reversed(contour));
    }
    return result;
}

} // namespace

std::optional<Outline> remove_overlaps(const Outline &outline, Direction direction, const Rational &tolerance) {
    return run(outline, nullptr, BooleanOp::unite, direction, tolerance);
}

std::optional<Outline> combine(const Outline &a, const Outline &b, BooleanOp op, Direction direction,
                               const Rational &tolerance) {
    return run(a, &b, op, direction, tolerance);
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
