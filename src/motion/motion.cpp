#include <glyphometry/motion.hpp>

#include <algorithm>
#include <map>
#include <utility>

namespace glyphometry {
namespace {

using Integer = boost::multiprecision::cpp_int;

struct Stop {
    MotionStatus status;
    const char* reason;
};

struct Work {
    const MotionLimits& limits;
    std::stop_token cancel;
    std::size_t used = 0;
    std::size_t segments = 0;

    void take(std::size_t count = 1) {
        if (cancel.stop_requested()) throw Stop{MotionStatus::cancelled, "cancelled"};
        if (count > limits.max_work - used) throw Stop{MotionStatus::budget_exhausted, "work_limit"};
        used += count;
    }

    void admit_segments(std::size_t count) {
        const auto cap = std::min<std::size_t>(limits.max_segments, 65536);
        if (count > cap - segments) throw Stop{MotionStatus::budget_exhausted, "segment_limit"};
        segments += count;
    }
};

unsigned bits(const Integer& n) {
    if (n == 0) return 1;
    return boost::multiprecision::msb(n < 0 ? -n : n) + 1;
}

Rational coordinate(const Rational& x, unsigned limit) {
    const Integer num = numerator(x), den = denominator(x);
    if (bits(num) > limit || bits(den) > limit)
        throw Stop{MotionStatus::budget_exhausted, "coordinate_bit_limit"};
    // Mixed rational/integer operations in some Boost versions can leave 0/d.
    // Equality of recorded coordinates is equality of their rational values.
    return Rational(num, den);
}

int compare_segments(const Segment& a, const Segment& b, Work& work) {
    work.take();
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    for (std::size_t i = 0; i < a.size(); ++i) {
        work.take();
        if (a[i] < b[i]) return -1;
        if (b[i] < a[i]) return 1;
    }
    return 0;
}

// A mismatch after k equal segments eliminates k+1 starts on the greater side.
std::size_t least_rotation(const Contour& c, Work& work) {
    const auto n = c.size();
    std::size_t i = 0, j = 1, k = 0;
    while (i < n && j < n && k < n) {
        const auto order = compare_segments(c[(i + k) % n], c[(j + k) % n], work);
        if (order == 0) {
            ++k;
            continue;
        }
        if (order > 0) {
            i += k + 1;
            if (i == j) ++i;
        } else {
            j += k + 1;
            if (i == j) ++j;
        }
        k = 0;
    }
    return std::min(i, j);
}

struct ShapeOrder {
    Work* work;
    bool operator()(const Contour& a, const Contour& b) const {
        work->take();
        if (a.size() != b.size()) return a.size() < b.size();
        for (std::size_t i = 0; i < a.size(); ++i) {
            const int order = compare_segments(a[i], b[i], *work);
            if (order != 0) return order < 0;
        }
        return false;
    }
};

struct ShapeGroup {
    std::vector<std::size_t> before, after;
};

using Groups = std::map<Contour, ShapeGroup, ShapeOrder>;

struct Anchor {
    Point point;
    Integer x, y; // Coordinates on the common integer lattice.
};

std::vector<Anchor> collect(const Outline& outline, Groups& groups, bool before, Work& work) {
    std::vector<Anchor> anchors;
    anchors.reserve(outline.contours.size());
    const auto coordinate_limit = std::min(work.limits.max_coordinate_bits, 512u);
    for (const auto& c : outline.contours) {
        work.take();
        if (c.empty()) throw Stop{MotionStatus::invalid_input, "empty_contour"};
        work.admit_segments(c.size());
        Contour normalized;
        normalized.reserve(c.size());
        std::optional<Point> anchor;
        const Point* previous = nullptr;
        for (const auto& s : c) {
            work.take();
            if (s.size() < 2 || s.size() > 4)
                throw Stop{MotionStatus::invalid_input, "invalid_segment_degree"};
            auto& segment = normalized.emplace_back();
            segment.reserve(s.size());
            for (const auto& p : s) {
                work.take();
                Point q{coordinate(p.x, coordinate_limit), coordinate(p.y, coordinate_limit)};
                if (!anchor || q < *anchor) anchor = q;
                segment.push_back(std::move(q));
            }
            if (previous && *previous != segment.front())
                throw Stop{MotionStatus::invalid_input, "discontinuous_contour"};
            previous = &segment.back();
        }
        if (*previous != normalized.front().front()) throw Stop{MotionStatus::invalid_input, "open_contour"};

        for (auto& segment : normalized) {
            for (auto& p : segment) {
                work.take();
                p.x -= anchor->x;
                p.y -= anchor->y;
            }
        }
        const auto first = least_rotation(normalized, work);
        work.take(normalized.size());
        std::rotate(normalized.begin(), normalized.begin() + first, normalized.end());
        auto& group = groups.try_emplace(std::move(normalized)).first->second;
        (before ? group.before : group.after).push_back(anchors.size());
        anchors.push_back({*anchor, 0, 0});
    }
    return anchors;
}

Integer lattice_scale(std::vector<Anchor>& before, std::vector<Anchor>& after, Work& work) {
    Integer scale = 1;
    for (const auto* side : {&before, &after}) {
        for (const auto& a : *side) {
            for (const auto* coord : {&a.point.x, &a.point.y}) {
                work.take();
                const Integer d = denominator(*coord);
                scale = (scale / boost::multiprecision::gcd(scale, d)) * d;
                if (bits(scale) > 8192)
                    throw Stop{MotionStatus::budget_exhausted, "anchor_lattice_bit_limit"};
            }
        }
    }
    for (auto* side : {&before, &after}) {
        for (auto& a : *side) {
            work.take();
            a.x = numerator(a.point.x) * (scale / denominator(a.point.x));
            a.y = numerator(a.point.y) * (scale / denominator(a.point.y));
        }
    }
    return scale;
}

struct ClassCosts {
    const ShapeGroup& group;
    const std::vector<Anchor>& before;
    const std::vector<Anchor>& after;

    Integer cost(std::size_t row, std::size_t column) const {
        const auto& a = before[group.before[row]];
        const auto& b = after[group.after[column]];
        const Integer dx = b.x - a.x;
        const Integer dy = b.y - a.y;
        return dx * dx + dy * dy;
    }
};

struct Assignment {
    // Row and column potentials use slot zero for the Hungarian algorithm's dummy column.
    // column_owner[j] is one-based, including its stored row index.
    std::vector<Integer> u, v;
    std::vector<std::size_t> column_owner;
};

Assignment minimum_assignment(const ClassCosts& costs, Work& work) {
    const auto n = costs.group.before.size();
    Assignment a{std::vector<Integer>(n + 1), std::vector<Integer>(n + 1),
                 std::vector<std::size_t>(n + 1)};
    for (std::size_t row = 1; row <= n; ++row) {
        work.take(n);
        std::vector<std::optional<Integer>> slack(n + 1);
        std::vector<std::size_t> predecessor(n + 1);
        std::vector<bool> visited(n + 1);
        a.column_owner[0] = row;
        std::size_t column = 0;
        do {
            visited[column] = true;
            const auto i = a.column_owner[column];
            std::size_t next = 0;
            for (std::size_t j = 1; j <= n; ++j) {
                work.take();
                if (visited[j]) continue;
                Integer reduced = costs.cost(i - 1, j - 1) - a.u[i] - a.v[j];
                if (!slack[j] || reduced < *slack[j]) {
                    slack[j] = std::move(reduced);
                    predecessor[j] = column;
                }
                if (!next || *slack[j] < *slack[next]) next = j;
            }
            const Integer delta = *slack[next];
            for (std::size_t j = 0; j <= n; ++j) {
                work.take();
                if (visited[j]) {
                    a.u[a.column_owner[j]] += delta;
                    a.v[j] -= delta;
                } else {
                    *slack[j] -= delta;
                }
            }
            column = next;
        } while (a.column_owner[column] != 0);
        do {
            work.take();
            const auto previous = predecessor[column];
            a.column_owner[column] = a.column_owner[previous];
            column = previous;
        } while (column != 0);
    }
    return a;
}

// An admissible tight edge can replace its assigned edge exactly when it
// lies on an alternating cycle. Contract each assigned edge to a row vertex.
std::vector<std::size_t> components(const std::vector<unsigned char>& adjacency,
                                    std::size_t n, Work& work) {
    std::vector<std::size_t> order;
    std::vector<bool> seen(n);
    auto postorder = [&](auto&& self, std::size_t v) -> void {
        seen[v] = true;
        for (std::size_t w = 0; w < n; ++w) {
            work.take();
            if (!seen[w] && adjacency[v * n + w]) self(self, w);
        }
        order.push_back(v);
    };
    for (std::size_t v = 0; v < n; ++v)
        if (!seen[v]) postorder(postorder, v);
    std::vector<std::size_t> component(n, n);
    auto visit_transpose = [&](auto&& self, std::size_t v, std::size_t root) -> void {
        component[v] = root;
        for (std::size_t w = 0; w < n; ++w) {
            work.take();
            if (component[w] == n && adjacency[w * n + v]) self(self, w, root);
        }
    };
    for (auto it = order.rbegin(); it != order.rend(); ++it)
        if (component[*it] == n) visit_transpose(visit_transpose, *it, *it);
    return component;
}

void solve_group(const ClassCosts& costs, const Integer& scale_squared, MotionResult& result,
                 std::vector<std::vector<MotionEdge>>& by_row, Work& work) {
    const auto& group = costs.group;
    const auto n = group.before.size();
    const auto a = minimum_assignment(costs, work);
    work.take(n * n);
    std::vector<unsigned char> tight(n * n);
    Integer group_cost = 0;
    for (std::size_t j = 0; j < n; ++j) {
        const auto owner = a.column_owner[j + 1] - 1;
        result.assignment[group.before[owner]] = group.after[j];
        result.row_dual[group.before[owner]] = Rational(a.u[owner + 1], scale_squared);
        result.column_dual[group.after[j]] = Rational(a.v[j + 1], scale_squared);
        group_cost += costs.cost(owner, j);
        for (std::size_t i = 0; i < n; ++i) {
            work.take();
            tight[i * n + owner] = costs.cost(i, j) == a.u[i + 1] + a.v[j + 1];
        }
    }
    result.minimum_cost += Rational(group_cost, scale_squared);
    const auto component = components(tight, n, work);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            work.take();
            const auto owner = a.column_owner[j + 1] - 1;
            if (!tight[i * n + owner] || component[i] != component[owner]) continue;
            const auto& p = costs.before[group.before[i]].point;
            const auto& q = costs.after[group.after[j]].point;
            by_row[group.before[i]].push_back({group.before[i], group.after[j], {q.x - p.x, q.y - p.y}});
        }
    }
}

} // namespace

const char* motion_status_name(MotionStatus status) {
    switch (status) {
    case MotionStatus::certified: return "certified";
    case MotionStatus::incompatible: return "incompatible";
    case MotionStatus::unsupported: return "unsupported";
    case MotionStatus::budget_exhausted: return "budget_exhausted";
    case MotionStatus::cancelled: return "cancelled";
    case MotionStatus::invalid_input: return "invalid_input";
    }
    return "invalid_input";
}

MotionResult minimum_contour_motion(const Outline& before, const Outline& after,
                                    const MotionLimits& limits, std::stop_token cancel) {
    Work work{limits, cancel};
    try {
        work.take();
        if (!before.units_per_em || !after.units_per_em || before.frame.empty() || after.frame.empty())
            throw Stop{MotionStatus::invalid_input, "invalid_coordinate_frame"};
        work.take(before.frame.size());
        work.take(after.frame.size());
        if (before.units_per_em != after.units_per_em || before.frame != after.frame)
            throw Stop{MotionStatus::unsupported, "coordinate_frame_or_units_mismatch"};
        const auto cap = std::min<std::size_t>(limits.max_contours, 128);
        if (before.contours.size() > cap || after.contours.size() > cap)
            throw Stop{MotionStatus::budget_exhausted, "contour_limit"};

        Groups groups{ShapeOrder{&work}};
        auto left = collect(before, groups, true, work);
        auto right = collect(after, groups, false, work);
        if (left.size() != right.size())
            throw Stop{MotionStatus::incompatible, "contour_count_mismatch"};
        for (const auto& [shape, group] : groups) {
            work.take();
            if (group.before.size() != group.after.size())
                throw Stop{MotionStatus::incompatible, "shape_multiplicity_mismatch"};
        }
        const Integer scale = lattice_scale(left, right, work);
        const Integer squared_scale = scale * scale;
        MotionResult result;
        result.assignment.resize(left.size());
        result.row_dual.resize(left.size());
        result.column_dual.resize(left.size());
        std::vector<std::vector<MotionEdge>> by_row(left.size());
        for (const auto& [shape, group] : groups)
            solve_group({group, left, right}, squared_scale, result, by_row, work);
        for (auto& edges : by_row) {
            work.take(edges.size());
            result.optimal_edges.insert(result.optimal_edges.end(),
                                        std::make_move_iterator(edges.begin()),
                                        std::make_move_iterator(edges.end()));
        }
        work.take(0);
        result.status = MotionStatus::certified;
        result.reason = "minimum_squared_translation";
        result.work = work.used;
        return result;
    } catch (const Stop& stop) {
        MotionResult result;
        result.status = stop.status;
        result.reason = stop.reason;
        result.work = work.used;
        return result;
    }
}

} // namespace glyphometry
