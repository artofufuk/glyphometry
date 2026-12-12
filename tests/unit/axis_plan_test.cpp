#include "../fixtures/variable_font.hpp"
#include <glyphometry/deviation.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using namespace glyphometry;
using Profile = std::array<int, 9>;

void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

// The middle on-curve node is displaced vertically. Each of seven
// independent tents has unit support radius in eighths of the axis.
VariableFont profile_font(const Profile &height) {
    using namespace fixtures::variable_data;
    auto tables = fixtures::variable_tables(fixtures::VariableCase::standard);
    Bytes program;
    words(program, {7, 4 + 7 * 16});
    for (int i = 1; i <= 7; ++i)
        words(program, {10, 0xe000, i * 2048, 0, (i - 1) * 2048, 0, (i + 1) * 2048, 0});
    for (std::size_t i = 1; i <= 7; ++i)
        program.insert(program.end(), {3, 2, 1, 1, 1, 0x82, 2, 0, static_cast<std::uint8_t>(height[i]), 0});
    const int end = static_cast<int>(program.size() / 2);
    Bytes table;
    words(table, {1, 0, 2, 0, 0, 0, 3, 0, 0, 28, 0, 0, end, end});
    table.insert(table.end(), program.begin(), program.end());
    tables["gvar"] = std::move(table);
    return VariableFont(glyphometry::fixtures::variable_data::sfnt(tables));
}

// Direct integer comparisons on the known profile, independent of
// tuple decoding, rational curve extrema and the shortest path solver.
bool fits(const Profile &height, unsigned left, unsigned right, int tolerance) {
    for (auto i = left + 1; i < right; ++i) {
        const int span = static_cast<int>(right - left), step = static_cast<int>(i - left);
        const int residual = span * (height[i] - height[left]) - step * (height[right] - height[left]);
        if (std::abs(residual) > span * tolerance)
            return false;
    }
    return true;
}

unsigned minimum(const Profile &height, unsigned end, int tolerance) {
    unsigned best = end;
    for (unsigned mask = 0; mask < (1u << (end - 1)); ++mask) {
        const auto count = 1u + static_cast<unsigned>(std::popcount(mask));
        if (count >= best)
            continue;
        unsigned previous = 0;
        for (unsigned i = 1; i <= end; ++i) {
            if (i < end && !(mask & (1u << (i - 1))))
                continue;
            if (!fits(height, previous, i, tolerance))
                break;
            previous = i;
        }
        if (previous == end)
            best = count;
    }
    return best;
}

void generated() {
    std::mt19937 rng(19);
    for (unsigned n = 0; n < 64; ++n) {
        Profile height{};
        for (std::size_t i = 1; i <= 7; ++i)
            height[i] = static_cast<int>(rng() % 81) - 40;
        const auto font = profile_font(height);
        const int tolerance = static_cast<int>(rng() % 45);
        DeviationOptions query;
        query.ranges = {{0, 0, 1}};
        query.threshold = tolerance;
        const auto plan = plan_axis(font, query).plan.value();
        check(plan.glyphs == 3 && plan.candidates.size() == height.size(), "complete candidate set");
        check(plan.retained.front() == 0 && plan.retained.back() == 1, "fixed endpoints");
        for (unsigned end = 1; end <= 8; ++end)
            check(plan.minimum_intervals[end] == minimum(height, end, tolerance), "non-minimal prefix");
        check(plan.retained.size() == plan.minimum_intervals.back() + 1, "path size");
        for (const auto &[i, j, gid] : plan.rejected)
            check(gid == 1 && !fits(height, static_cast<unsigned>(i), static_cast<unsigned>(j), tolerance),
                  "rejected feasible shortcut");

        Rational peak = 0;
        for (std::size_t i = 1; i < plan.retained.size(); ++i) {
            const auto a = (8 * plan.retained[i - 1]).convert_to<unsigned>();
            const auto b = (8 * plan.retained[i]).convert_to<unsigned>();
            check(a < b && b <= 8 && fits(height, a, b, tolerance), "infeasible retained path");
            for (auto k = a + 1; k < b; ++k) {
                const Rational y = height[a] + Rational(k - a, b - a) * (height[b] - height[a]);
                peak = std::max(peak, Rational(abs(y - height[k])));
            }
        }
        check(plan.peak_squared == MeasureInterval{peak * peak, peak * peak}, "plan peak");
    }
}

void contracts() {
    const VariableFont font(fixtures::variable_font());
    DeviationOptions query;
    query.ranges = {{0, 0, 1}};
    query.fixed = {0, Rational(1, 2)};
    query.threshold = 59;
    const auto strict = plan_axis(font, query);
    check(strict.plan && strict.plan->retained.size() == 3, "lost required peak");
    const std::array<GlyphId, 1> empty{0};
    check(plan_axis(font, query, empty).plan.value().retained.size() == 2, "selection ignored");
    AxisPlanLimits limits;
    limits.max_work = strict.stats.work - 1;
    const auto stop = plan_axis(font, query, {}, limits);
    check(!stop.plan && stop.stop_reason == StopReason::work_limit, "incomplete plan exposed");
    limits = {};
    limits.max_candidates = 2;
    check(!plan_axis(font, query, {}, limits).plan, "candidate limit");
    query.threshold = 60;
    check(plan_axis(font, query).plan.value().retained.size() == 2, "equality should permit shortcut");
    const std::array<GlyphId, 2> twice{1, 1};
    try {
        (void)plan_axis(font, query, twice);
    } catch (const std::invalid_argument &) {
        return;
    }
    throw std::runtime_error("duplicate selection");
}
} // namespace

int main() {
    try {
        contracts();
        generated();
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
