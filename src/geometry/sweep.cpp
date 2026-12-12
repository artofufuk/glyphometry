#include "sweep_internal.hpp"
#include "bezier_split.hpp"

namespace glyphometry::sweep_detail {

Point difference(const Point &p, const Point &q) {
    return {p.x - q.x, p.y - q.y};
}

Point mix(const Point &a, const Point &b, const Rational &t) {
    return {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
}

Rational cross(const Point &a, const Point &b) {
    return a.x * b.y - a.y * b.x;
}

Rational square(const Point &v) {
    return v.x * v.x + v.y * v.y;
}

Rational closest_parameter(const Point &a, const Point &b) {
    const auto delta = difference(b, a);
    const Rational top = -(a.x * delta.x + a.y * delta.y);
    if (top <= 0)
        return 0;
    const auto bottom = square(delta);
    if (top >= bottom)
        return 1;
    return top / bottom;
}

Point evaluate_local(Segment controls, const Rational &t) {
    for (std::size_t n = controls.size(); n > 1; --n)
        for (std::size_t i = 1; i < n; ++i)
            controls[i - 1] = mix(controls[i - 1], controls[i], t);
    return controls.front();
}

struct Vertex {
    Point p;
    std::uint8_t id{};

    Rational parameter(unsigned axis, std::size_t degree) const {
        return Rational(axis == 0 ? (id / 4) % 4 : id % 4, degree);
    }
};

std::vector<Vertex> hull(const Curves &a, const Curves &b, const ComparisonBudget &budget) {
    std::vector<Vertex> points;
    points.reserve(2 * a[0].size() * b[0].size());
    for (unsigned k = 0; k < 2; ++k)
        for (std::size_t i = 0; i < a[k].size(); ++i)
            for (std::size_t j = 0; j < b[k].size(); ++j) {
                auto p = difference(a[k][i], b[k][j]);
                points.push_back({std::move(p), static_cast<std::uint8_t>(16 * k + 4 * i + j)});
            }
    budget.visit(points.size());
    std::sort(points.begin(), points.end(),
              [](const Vertex &x, const Vertex &y) { return x.p < y.p || (x.p == y.p && x.id < y.id); });
    points.erase(
        std::unique(points.begin(), points.end(), [](const Vertex &x, const Vertex &y) { return x.p == y.p; }),
        points.end());
    if (points.size() <= 2)
        return points;

    std::vector<Vertex> boundary;
    auto append = [&](const Vertex &v, std::size_t base) {
        while (boundary.size() >= base + 2) {
            const auto &o = boundary[boundary.size() - 2].p;
            if (budget.bounded(cross(difference(boundary.back().p, o), difference(v.p, o))) > 0)
                break;
            boundary.pop_back();
        }
        boundary.push_back(v);
    };
    for (const auto &p : points)
        append(p, 0);
    const auto base = boundary.size() - 1;
    for (auto it = points.rbegin() + 1; it != points.rend(); ++it)
        append(*it, base);
    boundary.pop_back();
    return boundary;
}

// Convex weights on control differences give trial curve parameters.
// Only evaluation on the actual curves can certify the upper bound.
Projection project(const Curves &a, const Curves &b, const ComparisonBudget &budget) {
    const auto polygon = hull(a, b, budget);
    const std::array degree{a[0].size() - 1, b[0].size() - 1};
    Projection result;
    const Vertex &x = polygon.front();
    for (std::size_t i = 2; i < polygon.size(); ++i) {
        const auto &y = polygon[i - 1], &z = polygon[i];
        const Rational u = cross(y.p, z.p), v = cross(z.p, x.p), w = cross(x.p, y.p);
        if (u < 0 || v < 0 || w < 0)
            continue;
        // The origin lies in this triangle of the convex fan.
        for (unsigned d = 0; d < 2; ++d) {
            const auto n = degree[d];
            result.parameters[d] = budget.bounded(
                (u * x.parameter(d, n) + v * y.parameter(d, n) + w * z.parameter(d, n)) / (u + v + w));
        }
        return result;
    }
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const auto &p = polygon[i], &q = polygon[(i + 1) % polygon.size()];
        const auto t = budget.bounded(closest_parameter(p.p, q.p));
        const auto d2 = budget.bounded(square(mix(p.p, q.p, t)));
        if (i && d2 >= result.lower)
            continue;
        result.lower = d2;
        result.closest = mix(p.p, q.p, t);
        result.support = d2 == 0 ? SweepNode{} : SweepNode{SweepStep::support, p.id, q.id};
        for (unsigned d = 0; d < 2; ++d)
            result.parameters[d] =
                budget.bounded((1 - t) * p.parameter(d, degree[d]) + t * q.parameter(d, degree[d]));
    }
    return result;
}

Rational dot(const Point &p, const Point &q) {
    return p.x * q.x + p.y * q.y;
}

// Each Bernstein coefficient of ||A(u,t) - B(v,t)||^2 in u,v is a
// quadratic in t. Accumulate its power coefficients before minimizing
// on [0,1]. The sum of product weights supplies the normalization.
std::vector<Quadratic> coefficient_net(const Curves &a, const Curves &b, const ComparisonBudget &budget) {
    struct Term {
        Point origin, velocity;
        std::size_t index;
        unsigned weight;
    };
    constexpr unsigned choose[4][4]{{1}, {1, 1}, {1, 2, 1}, {1, 3, 3, 1}};
    const auto m = a[0].size() - 1, n = b[0].size() - 1;
    const auto width = 2 * n + 1;
    std::vector<Term> terms;
    terms.reserve((m + 1) * (n + 1));
    for (std::size_t i = 0; i <= m; ++i)
        for (std::size_t j = 0; j <= n; ++j) {
            const auto start = difference(a[0][i], b[0][j]);
            terms.push_back({start, difference(difference(a[1][i], b[1][j]), start), width * i + j,
                             choose[m][i] * choose[n][j]});
        }

    std::vector<Quadratic> coefficients((2 * m + 1) * width);
    for (std::size_t i = 0; i < terms.size(); ++i) {
        const auto &p = terms[i];
        for (std::size_t j = i; j < terms.size(); ++j) {
            const auto &q = terms[j];
            auto &c = coefficients[p.index + q.index];
            const auto w = p.weight * q.weight * (i == j ? 1u : 2u);
            c.weight += w;
            c.c = budget.bounded(c.c + w * dot(p.origin, q.origin));
            c.b = budget.bounded(c.b + w * (dot(p.origin, q.velocity) + dot(q.origin, p.velocity)));
            c.a = budget.bounded(c.a + w * dot(p.velocity, q.velocity));
        }
    }
    return coefficients;
}

Rational coefficient_bound(const Curves &a, const Curves &b, const ComparisonBudget &budget) {
    const auto coefficients = coefficient_net(a, b, budget);
    Rational bound = budget.bounded(coefficients.front().minimum());
    for (const auto &c : coefficients)
        bound = std::min(bound, budget.bounded(c.minimum()));
    return bound;
}

SweepWitness sample(const Cell &cell, const std::array<Rational, 2> &uv, const ComparisonBudget &budget) {
    std::array<Point, 2> a, b;
    for (unsigned k = 0; k < 2; ++k) {
        a[k] = evaluate_local(cell.a[k], uv[0]);
        b[k] = evaluate_local(cell.b[k], uv[1]);
    }
    // For fixed u and v the relative position is affine in the shared
    // axis. Its closest point can be strictly between two dyadic samples.
    const auto t = budget.bounded(closest_parameter(difference(a[0], b[0]), difference(a[1], b[1])));
    SweepWitness witness{cell.left, cell.right, budget.bounded(cell.spans[2].at(t)), mix(a[0], a[1], t),
                         mix(b[0], b[1], t)};
    witness.left.parameter = budget.bounded(cell.spans[0].at(uv[0]));
    witness.right.parameter = budget.bounded(cell.spans[1].at(uv[1]));
    return witness;
}

Rational curve_variation(const Curves &curves) {
    const auto degree = curves[0].size() - 1;
    Rational d2{};
    for (const auto &c : curves)
        for (std::size_t i = 1; i < c.size(); ++i)
            d2 = std::max(d2, square(difference(c[i], c[i - 1])));
    return d2 * degree * degree;
}

// Common translation cancels in the bound on the axis derivative.
unsigned longest(const Cell &cell, const ComparisonBudget &budget) {
    std::array<Rational, 3> d{curve_variation(cell.a), curve_variation(cell.b), 0};
    for (std::size_t i = 0; i < cell.a[0].size(); ++i) {
        const auto p = difference(cell.a[1][i], cell.a[0][i]);
        for (std::size_t j = 0; j < cell.b[0].size(); ++j) {
            const auto q = difference(cell.b[1][j], cell.b[0][j]);
            d[2] = std::max(d[2], budget.bounded(square(difference(p, q))));
        }
    }
    if (d[2] >= d[0] && d[2] >= d[1])
        return 2;
    return d[0] >= d[1] ? 0 : 1;
}

void bisect(Cell &low, Cell &high, unsigned axis) {
    ++low.depth;
    ++high.depth;
    low.spans[axis].hi = high.spans[axis].lo = low.spans[axis].at(Rational(1, 2));
    if (axis < 2) {
        auto &a = axis == 0 ? low.a : low.b;
        auto &b = axis == 0 ? high.a : high.b;
        for (unsigned k = 0; k < 2; ++k) {
            auto halves = detail::halves(std::move(a[k]));
            a[k] = std::move(halves.first);
            b[k] = std::move(halves.second);
        }
    } else {
        auto half = [](Curves &a, Curves &b) {
            for (std::size_t i = 0; i < a[0].size(); ++i)
                a[1][i] = b[0][i] = mix(a[0][i], a[1][i], Rational(1, 2));
        };
        half(low.a, high.a);
        half(low.b, high.b);
    }
}

// Test sqrt(upper) - sqrt(lower) <= tolerance without rounding either root.
bool narrow(const MeasureInterval &d2, const Rational &tolerance) {
    const Rational t2 = tolerance * tolerance;
    const Rational rest = d2.upper - d2.lower - t2;
    return rest <= 0 || rest * rest <= 4 * t2 * d2.lower;
}

Cell Forest::root(OutlineMotion a, OutlineMotion b, std::size_t i, std::size_t j, std::size_t k, std::size_t l) {
    const auto index = branches.size();
    branches.emplace_back();
    Cell cell{{a.start.contours[i][j], a.end.contours[i][j]},
              {b.start.contours[k][l], b.end.contours[k][l]},
              {i, j, 0},
              {k, l, 0}};
    cell.tree = index;
    return cell;
}

Cell Forest::split(Cell &low, unsigned axis) {
    const SweepStep cuts[]{SweepStep::split_left, SweepStep::split_right, SweepStep::split_axis};
    branches[low.tree] = {{cuts[axis], 0, 0}, branches.size()};
    low.tree = branches.size();
    branches.resize(branches.size() + 2);
    Cell high = low;
    ++high.tree;
    bisect(low, high, axis);
    return high;
}

void Forest::emit(std::size_t index, std::vector<SweepNode> &out) const {
    const auto &branch = branches[index];
    out.push_back(branch.node);
    if (branch.children) {
        emit(branch.children, out);
        emit(branch.children + 1, out);
    }
}

std::vector<SweepNode> Forest::partition(std::size_t roots) const {
    std::vector<SweepNode> out;
    out.reserve(branches.size());
    for (std::size_t i = 0; i < roots; ++i)
        emit(i, out);
    return out;
}

class Search {
    const SweepOptions &options;
    ComparisonBudget &budget;
    std::priority_queue<Cell> pending;
    std::optional<Rational> frozen;
    SweepCertificate proof;
    bool sampled = false;

    void consider(const Cell &cell, const std::array<Rational, 2> &uv) {
        auto witness = sample(cell, uv, budget);
        const auto upper = budget.bounded(square(difference(witness.point_left, witness.point_right)));
        if (!sampled || upper < proof.distance2.upper) {
            sampled = true;
            proof.distance2.upper = upper;
            proof.witness = std::move(witness);
        }
    }

  public:
    Forest forest;
    Search(const SweepOptions &options, ComparisonBudget &budget) : options(options), budget(budget) {}
    bool met(const SweepCertificate &certificate) const {
        return narrow(certificate.distance2, options.tolerance);
    }

    void visit(Cell cell) {
        budget.visit();
        if (sampled && proof.distance2.upper == 0) {
            frozen = 0;
            return;
        }
        const auto projection = project(cell.a, cell.b, budget);
        forest.leaf(cell) = projection.support;
        cell.lower = projection.lower;
        if (!sampled || cell.lower < proof.distance2.upper) {
            consider(cell, projection.parameters);
            if (cell.lower < proof.distance2.upper)
                consider(cell, {Rational(1, 2), Rational(1, 2)});
        }
        if (cell.depth < options.max_depth && cell.lower < proof.distance2.upper)
            pending.push(std::move(cell));
        else if (!frozen || cell.lower < *frozen)
            frozen = cell.lower;
    }

    SweepCertificate refine() {
        const auto roots = forest.size();
        auto &leaves = budget.stats.certificate_pieces;
        leaves = roots;
        while (true) {
            budget.visit();
            const bool done = pending.empty() || (frozen && *frozen <= pending.top().lower);
            proof.distance2.lower = done ? *frozen : pending.top().lower;
            if (done || narrow(proof.distance2, options.tolerance) ||
                leaves >= budget.limits.max_certificate_pieces)
                break;
            Cell low = pending.top();
            pending.pop();
            // Pay for the polynomial test only at the front of the queue.
            // A stronger lower bound can retire a cell without a split.
            if (forest.leaf(low).step != SweepStep::bernstein) {
                const auto bound = coefficient_bound(low.a, low.b, budget);
                if (bound > low.lower) {
                    low.lower = bound;
                    forest.leaf(low) = {SweepStep::bernstein};
                    pending.push(std::move(low));
                    continue;
                }
            }
            const auto axis = longest(low, budget);
            auto high = forest.split(low, axis);
            visit(std::move(low));
            visit(std::move(high));
            ++leaves;
        }
        proof.partition = forest.partition(roots);
        return std::move(proof);
    }
};

bool compatible(OutlineMotion motion) {
    const auto &a = motion.start.contours, &b = motion.end.contours;
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].size() != b[i].size())
            return false;
        for (std::size_t j = 0; j < a[i].size(); ++j)
            if (a[i][j].size() != b[i][j].size())
                return false;
    }
    return true;
}

void validate(OutlineMotion a, OutlineMotion b, ComparisonBudget &budget) {
    const std::array inputs{&a.start, &a.end, &b.start, &b.end};
    std::array<std::size_t, 4> counts{};
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        counts[i] = budget.validate_input(*inputs[i]);
        if (inputs[i]->frame != a.start.frame || inputs[i]->units_per_em != a.start.units_per_em)
            throw SweepStatus::incompatible_masters;
    }
    if (!compatible(a) || !compatible(b))
        throw SweepStatus::incompatible_masters;
    if (!counts[0] || !counts[2])
        throw SweepStatus::empty;
    if (counts[0] > budget.limits.max_certificate_pieces / counts[2])
        throw SweepStatus::limit;
    budget.stats.left_segments = counts[0];
    budget.stats.right_segments = counts[2];
}

} // namespace glyphometry::sweep_detail

namespace glyphometry {

SweepResult sweep_clearance(OutlineMotion a, OutlineMotion b, const SweepOptions &options,
                            const ComparisonLimits &limits, std::stop_token stop) {
    if (options.tolerance < 0 || options.max_depth > 96)
        return {};
    return sweep_detail::run<SweepResult>(a, b, limits, stop, [&](detail::ComparisonBudget &budget) {
        if (detail::bit_size(options.tolerance) > limits.max_coordinate_bits)
            throw SweepStatus::limit;
        return sweep_detail::Search(options, budget);
    });
}

} // namespace glyphometry
