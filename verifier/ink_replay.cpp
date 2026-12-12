#include <glyphometry/ink_verifier.hpp>
#include "comparison_limits.hpp"
#include "ink_format.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <stdexcept>

namespace glyphometry::verification {
namespace {

using detail::ComparisonBudget;
using Counts = std::array<int, 3>;
using Areas = std::array<Rational, 4>;

void require(bool ok, const char *why) {
    if (!ok)
        throw std::invalid_argument(why);
}

Point blend(const Point &a, const Point &b, const Rational &t) {
    return {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
}

// P(t) and P'(t) from the last two points of de Casteljau's triangle.
std::pair<Point, Point> jet(Segment s, const Rational &t) {
    const auto degree = s.size() - 1;
    while (s.size() > 2) {
        for (std::size_t i = 1; i < s.size(); ++i)
            s[i - 1] = blend(s[i - 1], s[i], t);
        s.pop_back();
    }
    return {blend(s[0], s[1], t), {(s[1].x - s[0].x) * degree, (s[1].y - s[0].y) * degree}};
}

// Reconstruct each leaf directly from endpoint values and derivatives.
// This does not depend on the order or number of producer subdivisions.
Segment restrict_curve(const Segment &s, const Rational &u, const Rational &v) {
    const auto [a, da] = jet(s, u);
    const auto [b, db] = jet(s, v);
    if (s.size() == 2)
        return {a, b};
    const Rational h = (v - u) / 3;
    return {a, {a.x + h * da.x, a.y + h * da.y}, {b.x - h * db.x, b.y - h * db.y}, b};
}

Rational det(const Point &a, const Point &b, const Point &q) {
    return (a.y - b.y) * (q.x - a.x) + (b.x - a.x) * (q.y - a.y);
}

Rational hull_area(const Segment &s) {
    // Each triangulation of four points counts the hull once. If one
    // point is interior, the other three give one of the two copies.
    Rational sum{};
    for (unsigned i = 0; i < 4; ++i)
        sum += abs(det(s[i], s[(i + 1) % 4], s[(i + 2) % 4]));
    return sum / 4;
}

struct Arc {
    Segment s;
    Counts n;
    Rational x0, x1, y0, y1;

    Arc(const Segment &points, Counts weight) : s(points), n(weight), x0(s[0].x), x1(x0), y0(s[0].y), y1(y0) {
        for (const auto &p : s) {
            x0 = std::min(x0, p.x);
            x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y);
            y1 = std::max(y1, p.y);
        }
    }
};

// A balanced interval tree over control boxes. A chord and its leaf
// both project into this interval, so the same index serves all three
// independent queries (edge intersections, winding and isolation).
class Index {
    struct Entry {
        std::size_t id;
        Rational high;
    };
    const std::vector<Arc> &arcs;
    std::vector<Entry> tree;
    const ComparisonBudget &cost;

    const Rational &build(std::size_t begin, std::size_t end) {
        const auto mid = (begin + end) / 2;
        auto &high = tree[mid].high;
        if (begin < mid)
            high = std::max(high, build(begin, mid));
        if (mid + 1 < end)
            high = std::max(high, build(mid + 1, end));
        return high;
    }

    void query(std::size_t begin, std::size_t end, const Rational &lo, const Rational &hi,
               std::vector<std::size_t> &out) const {
        if (begin == end)
            return;
        const auto mid = (begin + end) / 2;
        if (tree[mid].high < lo || arcs[tree[begin].id].x0 > hi)
            return;
        const auto i = tree[mid].id;
        if (arcs[i].x0 <= hi && arcs[i].x1 >= lo) {
            cost.visit();
            out.push_back(i);
        }
        query(begin, mid, lo, hi, out);
        query(mid + 1, end, lo, hi, out);
    }

  public:
    Index(const std::vector<Arc> &data, const ComparisonBudget &budget) : arcs(data), cost(budget) {
        for (std::size_t i = 0; i < arcs.size(); ++i)
            tree.push_back({i, arcs[i].x1});
        std::sort(tree.begin(), tree.end(),
                  [&](const Entry &a, const Entry &b) { return arcs[a.id].x0 < arcs[b.id].x0; });
        if (!tree.empty())
            build(0, tree.size());
    }

    std::vector<std::size_t> overlap(const Rational &lo, const Rational &hi) const {
        std::vector<std::size_t> out;
        query(0, tree.size(), lo, hi, out);
        return out;
    }
};

struct PartitionReader {
    const std::vector<std::uint8_t> &depths;
    const ComparisonBudget &cost;
    std::size_t cursor{};
    std::map<Segment, Counts> groups{};

    void read(const Outline &outline, unsigned side, const Rational &scale) {
        constexpr std::uint64_t whole = std::uint64_t{1} << 40;
        for (const auto &contour : outline.contours)
            for (const auto &original : contour) {
                std::uint64_t tick = 0;
                while (tick < whole) {
                    cost.visit();
                    require(cursor < depths.size(), "incomplete subdivision");
                    const auto d = depths[cursor++];
                    require(d <= 40, "excessive subdivision depth");
                    const auto size = whole >> d;
                    require(tick % size == 0, "unaligned subdivision");
                    auto s = restrict_curve(original, Rational(tick, whole), Rational(tick + size, whole));
                    tick += size;
                    for (auto &p : s) {
                        p.x = cost.bounded(p.x * scale);
                        p.y = cost.bounded(p.y * scale);
                    }
                    if (s.size() == 4 && hull_area(s) == 0)
                        s = {s.front(), s.back()};
                    if (s.size() == 2 && s[0] == s[1])
                        continue;
                    const bool flip = std::lexicographical_compare(s.rbegin(), s.rend(), s.begin(), s.end());
                    if (flip)
                        std::reverse(s.begin(), s.end());
                    groups[s][side] += flip ? -1 : 1;
                }
            }
    }
};

bool has_separator(const Segment &a, const Segment &b) {
    // Try the normals of all control-point pairs, without constructing
    // a hull. A supporting line may pass through both sets.
    for (std::size_t i = 0; i < a.size(); ++i)
        for (std::size_t j = i + 1; j < a.size(); ++j) {
            if (a[i] == a[j])
                continue;
            bool plus = true, minus = true;
            for (const auto &p : a) {
                const auto d = det(a[i], a[j], p);
                plus &= d >= 0;
                minus &= d <= 0;
            }
            for (const auto &p : b) {
                const auto d = det(a[i], a[j], p);
                plus &= d <= 0;
                minus &= d >= 0;
            }
            if (plus || minus)
                return true;
        }
    return false;
}

bool isolated(const Arc &arc, const std::vector<Arc> &arcs, const Index &index) {
    for (const auto i : index.overlap(arc.x0, arc.x1)) {
        const auto &other = arcs[i];
        if (&arc == &other || arc.x0 >= other.x1 || arc.x1 <= other.x0 || arc.y0 >= other.y1 || arc.y1 <= other.y0)
            continue;
        if (!has_separator(arc.s, other.s) && !has_separator(other.s, arc.s))
            return false;
    }
    return true;
}

bool graph(const Segment &s) {
    const auto &a = s[0], &b = s[3];
    if (a == b)
        return false;
    const Rational u = det(a, b, s[1]), v = det(a, b, s[2]);
    if ((u < 0 && v > 0) || (v < 0 && u > 0))
        return false;
    const auto projection = [&](const Point &p) -> Rational { return p.x * (b.x - a.x) + p.y * (b.y - a.y); };
    return projection(a) <= projection(s[1]) && projection(s[1]) <= projection(s[2]) &&
           projection(s[2]) <= projection(b);
}

// Boole's quadrature is exact through degree five. The cross product
// P x P' has degree at most four for a cubic.
Rational integral(const Segment &s) {
    constexpr int weights[]{7, 32, 12, 32, 7};
    Rational sum{};
    for (int i = 0; i < 5; ++i) {
        const auto [p, d] = jet(s, Rational(i, 4));
        sum += weights[i] * (p.x * d.y - p.y * d.x);
    }
    return sum / 180 + (s.back().x * s.front().y - s.back().y * s.front().x) / 2;
}

unsigned state(const Counts &w, bool clip) {
    if (clip && w[2] == 0)
        return 0;
    return (w[0] ? 1U : 0U) + (w[1] ? 2U : 0U);
}

void add(Counts &w, const Counts &delta, int direction) {
    for (unsigned k = 0; k < 3; ++k)
        w[k] += direction * delta[k];
}

struct Line {
    Point a, b;
    Counts n;

    explicit Line(const Arc &arc) : a(arc.s.front()), b(arc.s.back()), n(arc.n) {
        if (a.x > b.x) {
            std::swap(a, b);
            for (auto &v : n)
                v = -v;
        }
    }

    Rational at(const Rational &x) const { return a.y + (x - a.x) * (b.y - a.y) / (b.x - a.x); }
};

struct Faces {
    Counts below{}, above{};
    bool duplicate{};
};

// Shoot upwards. The half-open convention counts a vertex only once.
// When several edges coincide, integrate their net jump exactly once.
Faces adjacent(const std::vector<Line> &lines, const Point &p, std::size_t current, const Index &index) {
    Faces faces;
    for (const auto i : index.overlap(p.x, p.x)) {
        const auto &line = lines[i];
        if (line.a.x > p.x || line.b.x <= p.x)
            continue;
        const Rational side = det(line.a, line.b, p);
        if (side == 0 && i < current) {
            faces.duplicate = true;
            return faces;
        }
        if (side > 0)
            add(faces.below, line.n, 1);
        if (side >= 0)
            add(faces.above, line.n, 1);
    }
    return faces;
}

std::vector<Rational> breaks(const Line &line, const std::vector<Line> &lines, const Index &index,
                             const ComparisonBudget &cost) {
    std::vector<Rational> cuts{line.a.x, line.b.x};
    for (auto id : index.overlap(line.a.x, line.b.x)) {
        const auto &other = lines[id];
        if (&line == &other || other.a.x >= line.b.x || other.b.x <= line.a.x)
            continue;
        const auto u = det(line.a, line.b, other.a);
        const auto v = det(line.a, line.b, other.b);
        if (u == 0 && other.a.x > line.a.x)
            cuts.push_back(other.a.x);
        if (v == 0 && other.b.x < line.b.x)
            cuts.push_back(other.b.x);
        if ((u < 0 && v > 0) || (v < 0 && u > 0)) {
            const Rational x = cost.bounded((v * other.a.x - u * other.b.x) / (v - u));
            if (line.a.x < x && x < line.b.x)
                cuts.push_back(x);
        }
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    return cuts;
}

// Integrate -y dx on each face boundary. Vertical segments contribute
// zero but still split other edges. No global scanline events are needed.
Areas polygon(const std::vector<Line> &lines, bool clip, const Index &index, const ComparisonBudget &cost) {
    Areas out{};
    for (std::size_t j = 0; j < lines.size(); ++j) {
        const auto &line = lines[j];
        if (line.a.x == line.b.x)
            continue;
        const auto knots = breaks(line, lines, index, cost);
        for (std::size_t i = 1; i < knots.size(); ++i) {
            const Rational x = cost.bounded((knots[i] + knots[i - 1]) / 2);
            const Rational y = cost.bounded(line.at(x));
            const auto faces = adjacent(lines, {x, y}, j, index);
            if (faces.duplicate)
                continue;
            const unsigned below = state(faces.below, clip), above = state(faces.above, clip);
            if (below == above)
                continue;
            const Rational amount = cost.bounded(y * (knots[i] - knots[i - 1]));
            if (below)
                out[below] = cost.bounded(out[below] + amount);
            if (above)
                out[above] = cost.bounded(out[above] - amount);
        }
    }
    return out;
}

void restore(const Arc &arc, const Rational &signed_area, const std::vector<Line> &lines, bool clip, Areas &area,
             const Index &index, const ComparisonBudget &cost) {
    Point q;
    for (const auto &p : arc.s) {
        q.x += p.x / 4;
        q.y += p.y / 4;
    }
    auto faces = adjacent(lines, q, 0, index);
    require(faces.below == faces.above, "ambiguous lens interior");
    auto w = faces.below;
    const auto before = state(w, clip);
    add(w, arc.n, signed_area > 0 ? 1 : -1);
    const auto after = state(w, clip);
    if (before)
        area[before] = cost.bounded(area[before] - abs(signed_area));
    if (after)
        area[after] = cost.bounded(area[after] + abs(signed_area));
}

InkCertificate reconstruct(const Outline &a, const Outline &b, const std::vector<std::uint8_t> &depths,
                           const std::optional<InkWindow> &window, const ComparisonBudget &cost) {
    const auto &limits = cost.limits;
    cost.visit();
    require(depths.size() <= limits.max_certificate_pieces && depths.size() <= 1'000'000, "piece limit");
    require(a.frame == b.frame && a.frame.size() <= 4096, "invalid frame");
    const auto na = cost.validate_input(a), nb = cost.validate_input(b);
    require(na <= depths.size() && nb <= depths.size() - na, "missing segments");
    if (window) {
        const auto &[x, y, r, t] = *window;
        for (const auto *v : {&x, &y, &r, &t})
            require(detail::bit_size(*v) <= limits.max_coordinate_bits, "window limit");
        require(x < r && y < t, "invalid window");
    }

    PartitionReader reader{depths, cost};
    reader.read(a, 0, 1);
    reader.read(b, 1, Rational(a.units_per_em, b.units_per_em));
    require(reader.cursor == depths.size(), "trailing subdivision");
    InkCertificate proof;
    proof.depths = depths;
    proof.window = window;
    proof.left_sha256 = canonical_outline_hash(a);
    proof.right_sha256 = canonical_outline_hash(b);

    std::vector<Arc> arcs;
    bool equal = true, opposite = true;
    for (const auto &[s, w] : reader.groups) {
        if (w == Counts{})
            continue;
        equal &= w[0] == w[1];
        opposite &= w[0] == -w[1];
        arcs.emplace_back(s, w);
    }
    proof.same_chain = equal || opposite;
    if (window) {
        const auto &[x, y, r, t] = *window;
        const Point corners[]{{x, y}, {x, t}, {r, t}, {r, y}, {x, y}};
        for (unsigned i = 0; i < 4; ++i)
            arcs.emplace_back(Segment{corners[i], corners[i + 1]}, Counts{0, 0, -1});
    }
    std::vector<Line> lines;
    for (const auto &arc : arcs)
        lines.emplace_back(arc);
    const Index index(arcs, cost);
    auto area = polygon(lines, window.has_value(), index, cost);
    for (const auto &arc : arcs) {
        if (arc.s.size() == 2 || (window && (arc.x0 >= window->xmax || arc.x1 <= window->xmin ||
                                             arc.y0 >= window->ymax || arc.y1 <= window->ymin)))
            continue;
        Rational error;
        if (graph(arc.s)) {
            const auto value = cost.bounded(integral(arc.s));
            if (isolated(arc, arcs, index)) {
                restore(arc, value, lines, window.has_value(), area, index, cost);
                continue;
            }
            error = abs(value);
        } else {
            error = cost.bounded(hull_area(arc.s));
        }
        if (arc.n[0])
            proof.left_error = cost.bounded(proof.left_error + error);
        if (arc.n[1])
            proof.right_error = cost.bounded(proof.right_error + error);
        proof.joint_error = cost.bounded(proof.joint_error + error);
    }
    require(area[1] >= 0 && area[2] >= 0 && area[3] >= 0, "negative area");
    proof.removed = std::move(area[1]);
    proof.added = std::move(area[2]);
    proof.shared = std::move(area[3]);
    cost.visit(0);
    return proof;
}

template <typename Check> Verdict replay(const ComparisonLimits &limits, std::stop_token stop, Check check) {
    WorkStats stats;
    const ComparisonBudget cost{limits, stop, stats};
    try {
        if (!check(cost))
            return {false, "ink certificate mismatch"};
        cost.visit(0);
        return {true, "verified"};
    } catch (StopReason reason) {
        if (reason == StopReason::cancelled)
            return {false, "cancelled"};
        if (reason == StopReason::invalid_outline)
            return {false, "invalid outline"};
        return {false, "ink replay limit"};
    } catch (const std::invalid_argument &error) {
        return {false, error.what()};
    }
}

} // namespace

Verdict verify_ink(const Outline &a, const Outline &b, const InkCertificate &proof,
                   const std::optional<InkWindow> &window, const ComparisonLimits &limits, std::stop_token stop) {
    return replay(limits, stop, [&](const ComparisonBudget &cost) {
        return reconstruct(a, b, proof.depths, window, cost) == proof;
    });
}

Verdict verify_ink_json(const Outline &a, const Outline &b, std::string_view json,
                        const std::optional<InkWindow> &window, const ComparisonLimits &limits,
                        std::stop_token stop) {
    return replay(limits, stop, [&](const ComparisonBudget &cost) {
        require(json.size() <= 4 * 1024 * 1024 && json.starts_with(detail::ink_prefix), "invalid ink document");
        const auto start = detail::ink_prefix.size();
        const auto end = json.find('"', start);
        require(end != std::string_view::npos && (end - start) % 2 == 0 &&
                    (end - start) / 2 <= limits.max_certificate_pieces && (end - start) / 2 <= 1'000'000,
                "bad depth stream");
        std::vector<std::uint8_t> depths;
        for (auto i = start; i < end; i += 2) {
            cost.visit();
            const auto hi = detail::ink_digits.find(json[i]), lo = detail::ink_digits.find(json[i + 1]);
            require(hi < 16 && lo < 16, "invalid depth digit");
            depths.push_back(static_cast<std::uint8_t>(hi * 16 + lo));
        }
        return encode_ink(reconstruct(a, b, depths, window, cost)) == json;
    });
}

} // namespace glyphometry::verification
