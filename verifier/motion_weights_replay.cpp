#include "internal.hpp"

#include <algorithm>
#include <array>
#include <compare>
#include <cstdint>
#include <map>
#include <numeric>
#include <optional>
#include <vector>

namespace glyphometry::verification::internal {
namespace {
using Integer = boost::multiprecision::cpp_int;
constexpr std::int64_t grid = 65536;
constexpr std::int64_t magnitude = std::int64_t{1} << 40;
constexpr std::size_t contour_limit = 6;
using Permutation = std::array<std::size_t, contour_limit>;

struct GridPoint {
    std::int64_t x, y;
    friend auto operator<=>(const GridPoint&, const GridPoint&) = default;
};
using GridContour = std::vector<std::vector<GridPoint>>;
struct GridCycle {
    GridPoint anchor;
    GridContour directed;
};
using GridOutline = std::vector<GridCycle>;

std::int64_t tick(const Rational& value) {
    const auto den = denominator(value);
    need(den <= grid && grid % den == 0 && value >= -magnitude && value <= magnitude,
         "motion sensitivity coordinate outside design lattice");
    const Integer scaled = numerator(value) * (grid / den);
    return scaled.convert_to<std::int64_t>();
}

GridOutline record(const Outline& input, std::size_t& segments, Budget& budget) {
    GridOutline outline;
    for (const auto& original : input.contours) {
        need(!original.empty() && original.size() <= 64 && original.size() <= 256 - segments,
             "motion sensitivity segment limit");
        segments += original.size();
        GridContour contour;
        for (const auto& s : original) {
            budget.visit();
            need(s.size() >= 2 && s.size() <= 4, "invalid motion sensitivity degree");
            auto& segment = contour.emplace_back();
            for (const auto& p : s) segment.push_back({tick(p.x), tick(p.y)});
        }
        for (std::size_t i = 0; i < contour.size(); ++i)
            need(contour[i].back() == contour[(i + 1) % contour.size()].front(),
                 "discontinuous motion sensitivity contour");
        // Translation must carry the least junction to the least junction.
        // Canonicalize each contour once using an exhaustive rotation search
        // on the integer grid, independent of any proposed correspondence.
        auto anchor = contour.front().front();
        for (const auto& segment : contour) anchor = std::min(anchor, segment.front());
        for (auto& segment : contour) {
            for (auto& p : segment) {
                p.x -= anchor.x;
                p.y -= anchor.y;
            }
        }
        std::size_t first = 0;
        const auto n = contour.size();
        for (std::size_t candidate = 1; candidate < n; ++candidate) {
            for (std::size_t k = 0; k < n; ++k) {
                budget.visit();
                const auto& s = contour[(candidate + k) % n];
                const auto& t = contour[(first + k) % n];
                if (s == t) continue;
                if (s < t) first = candidate;
                break;
            }
        }
        std::rotate(contour.begin(), contour.begin() + first, contour.end());
        outline.push_back({anchor, std::move(contour)});
    }
    return outline;
}

using Cost = std::pair<Integer, Integer>;

std::optional<Cost> axial_cost(const GridCycle& a, const GridCycle& b, Budget& budget) {
    if (a.directed.size() != b.directed.size()) return {};
    for (std::size_t i = 0; i < a.directed.size(); ++i) {
        budget.visit();
        if (a.directed[i] != b.directed[i]) return {};
    }
    const auto dx = b.anchor.x - a.anchor.x;
    const auto dy = b.anchor.y - a.anchor.y;
    return Cost{Integer(dx) * dx, Integer(dy) * dy};
}

using Lines = std::map<Cost, std::vector<Permutation>>;
struct Window {
    Rational lower = 0;
    std::optional<Rational> upper;
};

// Intersect H*lambda + V <= other_H*lambda + other_V with [0,+infinity).
// A closed interval can have equal endpoints. In particular costs tied at
// zero can be optimal there without ever being minimal at a positive weight.
std::optional<Window> interval(const Cost& line, const Lines& lines, Budget& budget) {
    Window result;
    std::size_t block = 0;
    for (const auto& entry : lines) {
        // Each visit admits at most eight fixed-size (<= 118-bit coefficient)
        // inequalities. This also bounds the delay between cancellation polls.
        if (block++ % 8 == 0) budget.visit();
        const auto& other = entry.first;
        if (line.first == other.first) {
            if (line.second > other.second) return {};
        } else if (line.first > other.first) {
            if (line.second > other.second) return {};
            const Rational cap{other.second - line.second, line.first - other.first};
            if (!result.upper || cap < *result.upper) result.upper = cap;
        } else if (line.second > other.second) {
            const Rational floor{line.second - other.second, other.first - line.first};
            if (floor > result.lower) result.lower = floor;
        }
        if (result.upper && result.lower > *result.upper) return {};
    }
    return result;
}

void equals(const json::value& value, const Rational& expected, const char* error) {
    need(value.is_string() && value.as_string() == expected.str(), error);
}

} // namespace

void replay_motion_weights(const std::array<Outline, 2>& inputs, const json::value& proof, Budget& budget) {
    const auto& obj = object(proof, {"model", "objective", "admissible", "regimes"});
    need(obj.at("model") == "directed-control-cycles/1" && obj.at("objective") == "lambda-x2-plus-y2/1",
         "unknown motion sensitivity objective or model");
    const auto n = inputs[0].contours.size();
    need(n == inputs[1].contours.size() && n <= contour_limit, "motion sensitivity contour limit");
    const auto admissible = index(obj.at("admissible"), 720);
    const auto& regimes = obj.at("regimes").as_array();
    need(admissible > 0 && regimes.size() <= admissible, "invalid motion sensitivity inventory");

    std::size_t segments = 0;
    const auto before = record(inputs[0], segments, budget);
    const auto after = record(inputs[1], segments, budget);
    std::array<std::array<std::optional<Cost>, contour_limit>, contour_limit> edge_costs;
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = 0; j < n; ++j)
            edge_costs[i][j] = axial_cost(before[i], after[j], budget);

    Lines lines;
    std::size_t feasible = 0;
    Permutation p{};
    std::iota(p.begin(), p.begin() + n, 0);
    do {
        budget.visit();
        Cost sum{};
        bool allowed = true;
        for (std::size_t i = 0; i < n; ++i) {
            const auto& edge = edge_costs[i][p[i]];
            if (!edge) {
                allowed = false;
                break;
            }
            sum.first += edge->first;
            sum.second += edge->second;
        }
        if (allowed) {
            lines[sum].push_back(p);
            ++feasible;
        }
    } while (std::next_permutation(p.begin(), p.begin() + n));
    need(feasible == admissible, "wrong admissible permutation count");

    const Integer unit = Integer(grid) * grid;
    std::size_t cursor = 0, total_assignments = 0;
    for (const auto& [cost, permutations] : lines) {
        const auto window = interval(cost, lines, budget);
        if (!window) continue;
        need(cursor < regimes.size(), "missing optimal motion regime");
        const auto& regime = object(regimes[cursor++], {"x2", "y2", "from", "through", "assignments"});
        equals(regime.at("x2"), Rational(cost.first, unit), "wrong horizontal cost or regime order");
        equals(regime.at("y2"), Rational(cost.second, unit), "wrong vertical cost or regime order");
        equals(regime.at("from"), window->lower, "wrong lower motion weight");
        if (window->upper) equals(regime.at("through"), *window->upper, "wrong upper motion weight");
        else need(regime.at("through").is_null(), "missing unbounded motion regime");
        const auto& associations = array(regime.at("assignments"), permutations.size());
        need(permutations.size() <= budget.limits.pieces - total_assignments, "motion permutation budget");
        total_assignments += permutations.size();
        for (std::size_t i = 0; i < permutations.size(); ++i) {
            budget.visit();
            const auto& row = array(associations[i], n);
            for (std::size_t j = 0; j < n; ++j)
                need(index(row[j], n - 1) == permutations[i][j], "wrong or unordered motion permutation");
        }
    }
    need(cursor == regimes.size(), "spurious optimal motion regime");
}
} // namespace glyphometry::verification::internal
