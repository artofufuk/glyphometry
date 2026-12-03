#include "internal.hpp"

#include <algorithm>
#include <bitset>
#include <optional>
#include <string_view>
#include <vector>

namespace glyphometry::verification::internal {
namespace {
constexpr std::size_t contour_cap = 128;
using Neighbours = std::bitset<contour_cap>;

// For a continuous contour, these directed control differences determine all
// its control records once one start point is known. The vector length is
// the degree, so a changed representation does not silently match.
struct Cycle {
    std::vector<Segment> differences;
    std::vector<std::size_t> prefix;
};

bool same_step(const Segment& a, const Segment& b, Budget& budget) {
    budget.visit();
    return a == b;
}

// A prefix table on the before cycle permits a linear scan of any candidate
// after cycle, including highly repetitive or degenerate contours.
Cycle read_cycle(const Contour& contour, bool build_prefix, Budget& budget) {
    need(!contour.empty(), "empty motion contour");
    Cycle cycle;
    cycle.differences.reserve(contour.size());
    for (std::size_t i = 0; i < contour.size(); ++i) {
        budget.visit();
        const auto& segment = contour[i];
        need(segment.size() >= 2 && segment.size() <= 4, "invalid motion degree");
        const auto& next = contour[(i + 1) % contour.size()];
        need(!next.empty() && segment.back() == next.front(), "open motion contour");
        Segment differences;
        differences.reserve(segment.size() - 1);
        for (std::size_t k = 1; k < segment.size(); ++k) {
            differences.push_back({segment[k].x - segment.front().x,
                                   segment[k].y - segment.front().y});
        }
        cycle.differences.push_back(std::move(differences));
    }
    if (build_prefix) {
        cycle.prefix.resize(contour.size());
        std::size_t k = 0;
        for (std::size_t i = 1; i < contour.size(); ++i) {
            const auto& step = cycle.differences[i];
            while (k && !same_step(step, cycle.differences[k], budget))
                k = cycle.prefix[k - 1];
            if (same_step(step, cycle.differences[k], budget)) ++k;
            cycle.prefix[i] = k;
        }
    }
    return cycle;
}

std::optional<std::size_t> cyclic_start(const Cycle& before, const Cycle& after, Budget& budget) {
    const auto n = before.differences.size();
    if (n != after.differences.size()) return {};
    std::size_t k = 0;
    // The second pass omits the last token. Thus every start from 0 to n-1
    // is tested once without duplicating the start at 0.
    for (unsigned pass = 0; pass != 2; ++pass) {
        for (std::size_t j = 0; j < n - pass; ++j) {
            const auto& step = after.differences[j];
            while (k && !same_step(step, before.differences[k], budget))
                k = before.prefix[k - 1];
            if (same_step(step, before.differences[k], budget)) ++k;
            if (k == n) return pass == 0 ? 0 : j + 1;
        }
    }
    return {};
}

// Squared distances and their assignment potentials can have larger
// numerators and denominators than the input coordinates. Bound the
// untrusted decimal work before multiprecision parsing.
Rational dual_value(const json::value& value, std::size_t max_bits, Budget& budget) {
    budget.visit();
    const auto& text = value.as_string();
    const std::size_t digits = max_bits / 3 + 2;
    need(!text.empty() && text.size() <= 2 * digits + 2, "motion dual text budget");
    const std::string_view token(text.data(), text.size());
    const auto slash = token.find('/');
    auto decimal = [&](std::string_view part, bool signed_value) {
        if (signed_value && part.starts_with('-')) part.remove_prefix(1);
        need(!part.empty() && part.size() <= digits &&
             (part.size() == 1 || part.front() != '0') &&
             std::all_of(part.begin(), part.end(), [](char ch) { return ch >= '0' && ch <= '9'; }),
             "invalid motion dual integer");
    };
    decimal(token.substr(0, slash), true);
    if (slash != token.npos) {
        const auto denominator_text = token.substr(slash + 1);
        decimal(denominator_text, false);
        need(denominator_text != "0", "zero motion dual denominator");
    }
    const Rational result{std::string(token)};
    need((abs(numerator(result)) >> max_bits) == 0 && (denominator(result) >> max_bits) == 0,
         "motion dual bit budget");
    need(text == result.str(), "noncanonical motion dual");
    return result;
}

void equal_rational(const json::value& field, const Rational& expected, const char* error) {
    need(field.is_string() && field.as_string() == expected.str(), error);
}
} // namespace

void replay_motion(const std::array<Outline, 2>& inputs, const json::value& proof, Budget& budget) {
    const auto& obj = object(proof, {"model", "objective", "cost", "assignment", "row_dual",
                                     "column_dual", "optimal_edges"});
    need(obj.at("model") == "directed-control-cycles/1" &&
         obj.at("objective") == "sum-squared-translation/1", "unknown motion model or objective");
    const auto& before = inputs[0].contours;
    const auto& after = inputs[1].contours;
    const std::size_t n = before.size();
    need(n == after.size() && n <= contour_cap, "incompatible motion contour counts");
    const auto& pairs = array(obj.at("assignment"), n);
    const auto& rows = array(obj.at("row_dual"), n);
    const auto& columns = array(obj.at("column_dual"), n);
    const auto& claimed = obj.at("optimal_edges").as_array();
    need(claimed.size() <= n * n && claimed.size() <= budget.limits.pieces,
         "motion edge count budget");

    std::vector<std::size_t> assigned(n), owner(n, n);
    std::vector<Rational> row_dual(n), column_dual(n);
    std::vector<Cycle> left, right;
    // The finite ceiling applies even if a caller raises its input budget.
    const auto dual_bits = std::min<std::size_t>(17408, (8 * n + 4) *
                                      std::min(256u, budget.limits.input_bits) + 16);
    for (std::size_t i = 0; i < n; ++i) {
        const auto j = index(pairs[i], n - 1);
        need(owner[j] == n, "motion assignment repeats a contour");
        owner[j] = i;
        assigned[i] = j;
        row_dual[i] = dual_value(rows[i], dual_bits, budget);
        column_dual[i] = dual_value(columns[i], dual_bits, budget);
        left.push_back(read_cycle(before[i], true, budget));
        right.push_back(read_cycle(after[i], false, budget));
    }

    std::vector<std::optional<Point>> tight(n * n);
    std::vector<Neighbours> reaches(n);
    Rational optimum = 0;
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            budget.visit();
            const auto start = cyclic_start(left[i], right[j], budget);
            if (!start) {
                need(assigned[i] != j, "motion assignment changes a directed contour");
                continue;
            }
            const auto& a = before[i].front().front();
            const auto& b = after[j][*start].front();
            const Point delta{b.x - a.x, b.y - a.y};
            const Rational cost = delta.x * delta.x + delta.y * delta.y;
            const Rational potential = row_dual[i] + column_dual[j];
            need(potential <= cost, "infeasible motion dual");
            if (assigned[i] == j) {
                need(potential == cost, "motion assignment is not tight");
                optimum += cost;
            }
            if (potential == cost) {
                tight[i * n + j] = delta;
                reaches[i].set(owner[j]);
            }
        }
    }
    equal_rational(obj.at("cost"), optimum, "wrong optimal motion cost");

    // Every optimal assignment uses only tight edges. Contract the selected
    // matching: a tight edge i -> j is exchangeable precisely when its target
    // owner reaches i, closing an alternating cycle. Its presence in one
    // optimum is enough; different listed edges need not coexist.
    for (std::size_t k = 0; k < n; ++k) {
        for (std::size_t i = 0; i < n; ++i) {
            budget.visit();
            if (reaches[i].test(k)) reaches[i] |= reaches[k];
        }
    }
    std::size_t cursor = 0;
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            budget.visit();
            const auto& delta = tight[i * n + j];
            if (!delta || !reaches[owner[j]].test(i)) continue;
            need(cursor < claimed.size(), "missing optimal motion edge");
            const auto& edge = array(claimed[cursor++], 4);
            need(index(edge[0], n - 1) == i && index(edge[1], n - 1) == j,
                 "wrong or unordered optimal motion edge");
            equal_rational(edge[2], delta->x, "wrong horizontal motion");
            equal_rational(edge[3], delta->y, "wrong vertical motion");
        }
    }
    need(cursor == claimed.size(), "extra optimal motion edge");
}
} // namespace glyphometry::verification::internal
