#include <glyphometry/truetype_plan.hpp>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
using namespace glyphometry;
using I = std::int64_t;

// Work in eighths of a design unit. All coordinates in the oracle stay
// integral, including implied points halfway between two snapped controls.
struct XY {
    I x{}, y{};
    XY operator+(XY p) const { return {x + p.x, y + p.y}; }
    XY operator-(XY p) const { return {x - p.x, y - p.y}; }
    XY operator*(I s) const { return {x * s, y * s}; }
    I dot(XY q) const { return x * q.x + y * q.y; }
    Point point() const { return {Rational(x, 8), Rational(y, 8)}; }
};

struct Node {
    XY start, handle;
    bool quadratic;
};
using Ring = std::vector<Node>;

XY snap(XY p) {
    const auto nearest = [](I n) { return 8 * (n >= 0 ? (n + 4) / 8 : -((3 - n) / 8)); };
    return {nearest(p.x), nearest(p.y)};
}

XY implied(XY a, XY b) {
    const XY sum = snap(a) + snap(b);
    return {sum.x / 2, sum.y / 2};
}

// Endpoints are attained. An interior extremum of a scalar quadratic
// has signed value (ac - b^2) / (a - 2b + c). For planar errors use
// the Bernstein hull on both dyadic children. Fail the test if a
// decision remains open. No finite set of samples establishes a pass.
bool within(XY a, XY b, XY c, I radius, unsigned depth = 0) {
    const I limit = radius * radius;
    if (a.dot(a) > limit || c.dot(c) > limit)
        return false;
    // The three interior Bernstein coefficients of squared distance.
    // A tangent control may lie outside the disk at any subdivision depth.
    if (a.dot(b) <= limit && b.dot(c) <= limit && a.dot(c) + 2 * b.dot(b) <= 3 * limit)
        return true;
    if (!depth && !a.y && !b.y && !c.y) {
        if ((a.x - b.x) * (c.x - b.x) <= 0)
            return true;
        const I d = a.x - 2 * b.x + c.x, v = a.x * c.x - b.x * b.x;
        return v * v <= radius * radius * d * d;
    }
    // At depth zero accepted endpoints and handles have components
    // of magnitude <= 8. Even 8 * 4^12 fits before squaring in int64.
    if (depth == 12)
        throw std::logic_error("undecided planar oracle case");
    const auto mid = a + b * 2 + c;
    return within(a * 4, (a + b) * 2, mid, radius * 4, depth + 1) &&
           within(mid, (b + c) * 2, c * 4, radius * 4, depth + 1);
}

bool omitted(unsigned mask, std::size_t i) { return (mask & (1u << i)) != 0; }

bool fits(const Ring &ring, unsigned mask, I radius) {
    const auto n = ring.size();
    const auto error = [&](std::size_t i) {
        const auto &p = ring[i];
        const auto q = omitted(mask, i) ? implied(ring[(i + n - 1) % n].handle, p.handle) : snap(p.start);
        return q - p.start;
    };
    for (std::size_t i = 0; i < n; ++i) {
        const auto &p = ring[i];
        const auto j = (i + 1) % n;
        if (!p.quadratic && (omitted(mask, i) || omitted(mask, j)))
            return false;
        // For lines the error is bounded by its two endpoint norms.
        if (!within(error(i), p.quadratic ? snap(p.handle) - p.handle : XY{}, error(j), radius))
            return false;
    }
    return true;
}

Outline original(const Ring &ring) {
    Outline out;
    auto &path = out.contours.emplace_back();
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const auto &p = ring[i];
        auto &edge = path.emplace_back();
        edge.push_back(p.start.point());
        if (p.quadratic)
            edge.push_back(p.handle.point());
        edge.push_back(ring[(i + 1) % ring.size()].start.point());
    }
    return out;
}

bool matches(const Ring &ring, unsigned mask, const std::vector<OutlinePoint> &stored) {
    std::vector<OutlinePoint> expected;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        if (!omitted(mask, i))
            expected.push_back({snap(ring[i].start).point(), true});
        if (ring[i].quadratic)
            expected.push_back({snap(ring[i].handle).point(), false});
    }
    return stored == expected;
}

struct Coverage {
    std::size_t queries{}, masks{}, feasible{}, conflicting{};
};

void compare(const std::vector<Ring> &rings, Coverage &coverage) {
    std::vector<Outline> masters;
    for (const auto &r : rings)
        masters.push_back(original(r));
    const auto candidate = quadratic_plan(masters, 1);
    if (!candidate.plan)
        throw std::logic_error("quadratic input rejected");

    const auto &ring = rings.front();
    const auto controls = std::count_if(ring.begin(), ring.end(), [](auto p) { return p.quadratic; });
    for (I radius : {0, 2, 3, 4, 5, 6, 8}) {
        ++coverage.queries;
        coverage.masks += 1u << ring.size();
        std::vector<unsigned> best;
        for (unsigned mask = 0; mask < (1u << ring.size()); ++mask) {
            if (!std::all_of(rings.begin(), rings.end(), [&](const Ring &r) { return fits(r, mask, radius); }))
                continue;
            if (!best.empty() && std::popcount(mask) > std::popcount(best.front()))
                best.clear();
            if (best.empty() || std::popcount(mask) == std::popcount(best.front()))
                best.push_back(mask);
        }

        const auto result = truetype_plan(masters, *candidate.plan, Rational(radius, 8));
        if (result.stop_reason != StopReason::none)
            throw std::runtime_error("unexpected stop");
        if (best.empty()) {
            // Distinguish a joint incompatibility from an impossible
            // rounding of a single master, using only the integer oracle.
            const auto possible = [&](const Ring &r) {
                for (unsigned mask = 0; mask < (1u << r.size()); ++mask)
                    if (fits(r, mask, radius))
                        return true;
                return false;
            };
            if (std::all_of(rings.begin(), rings.end(), possible))
                ++coverage.conflicting;
            if (result.plan || result.infeasible_contour != 0)
                throw std::runtime_error("accepted an infeasible mask");
            continue;
        }
        if (!result.plan || result.infeasible_contour)
            throw std::runtime_error("rejected a feasible mask");
        ++coverage.feasible;
        const auto &plan = *result.plan;
        const auto removed = static_cast<std::size_t>(std::popcount(best.front()));
        if (plan.masters.size() != rings.size() || plan.implied_points != removed ||
            plan.stored_points != ring.size() + controls - removed)
            throw std::runtime_error("incorrect optimal point counts");
        const auto agrees = [&](unsigned mask) {
            for (std::size_t m = 0; m < rings.size(); ++m)
                if (plan.masters[m].size() != 1 || !matches(rings[m], mask, plan.masters[m].front()))
                    return false;
            return true;
        };
        if (std::none_of(best.begin(), best.end(), agrees))
            throw std::runtime_error("stored coordinates or flags disagree with all common optima");
    }
}

// At radius 3 the snapped handle error (4,3) lies outside the disk.
// Choosing two adjacent implied nodes gives midpoint error (3,3/2).
// Both alternating patterns are optimal. Radius zero on the unperturbed
// pair admits all four implied nodes, including the initial one.
void alternating(Coverage &coverage) {
    for (I k : {0, 1}) {
        std::vector<Ring> rings;
        for (I width : {24, 40}) {
            auto &r = rings.emplace_back();
            for (XY p : {XY{0, 0}, XY{width, 0}, XY{2 * width, 32}, XY{width, 48}})
                r.push_back({{}, p - XY{4, 3} * k, true});
            for (unsigned i = 0; i < 4; ++i)
                r[i].start = implied(r[(i + 3) % 4].handle, r[i].handle) - XY{2, 0} * k;
        }
        compare(rings, coverage);
    }
}

void generated(Coverage &coverage) {
    std::mt19937 rng(71933);
    const auto perturb = [&] { return I(rng() % 9) - 4; };
    for (unsigned sample = 0; sample < 240; ++sample) {
        const unsigned n = 2 + sample % 6;
        std::vector<Ring> rings(2 + (sample / 6) % 3, Ring(n));
        const unsigned lines = (sample / 12) % 2 ? 1u << (rng() % n) : 0;
        const bool planar = (sample / 6) % 2;
        for (auto &r : rings) {
            for (unsigned i = 0; i < n; ++i) {
                r[i].quadratic = (lines & (1u << i)) == 0;
                r[i].handle = {9 * perturb(), planar ? 9 * perturb() : 0};
            }
            for (unsigned i = 0; i < n; ++i) {
                const XY base = implied(r[(i + n - 1) % n].handle, r[i].handle);
                const XY drift{perturb(), planar ? perturb() : 0};
                r[i].start = base + drift * (sample % 5 == 0 ? 2 : 1);
            }
        }
        compare(rings, coverage);
    }
}
} // namespace

int main() try {
    Coverage coverage;
    alternating(coverage);
    generated(coverage);
    if (!coverage.conflicting)
        throw std::runtime_error("missing cases with incompatible individual solutions");
    std::cout << "queries=" << coverage.queries << " masks=" << coverage.masks
              << " feasible=" << coverage.feasible << " conflicting=" << coverage.conflicting << '\n';
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
