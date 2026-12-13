#include <glyphometry/placement.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
using namespace glyphometry;
using I = std::int64_t;
constexpr I low = std::numeric_limits<I>::min(), high = std::numeric_limits<I>::max();

void check(bool predicate, const char *message) {
    if (!predicate)
        throw std::runtime_error(message);
}

template <class Exception, class F> void rejects(F f) {
    try {
        f();
    } catch (const Exception &) {
        return;
    }
    throw std::runtime_error("expected placement error");
}

void run_edges() {
    const GridBox viewport{0, 0, 12, 10};
    const std::array run{
        PlacedBox{std::nullopt, {low, high}},
        PlacedBox{GridBox{-2, 0, 3, 5}, {0, 1}},
        PlacedBox{GridBox{0, -2, 8, 3}, {7, 2}},
        PlacedBox{GridBox{-2, 0, 3, 5}, {0, 1}},
    };
    const auto fit = fit_run(run, viewport, {8, -2}).value();
    check(fit.bounds == GridBox{-2, 0, 15, 6}, "positioned union");
    check(fit.translations == GridBox{-1, -3, 0, 7} && fit.overflow == 3, "shared padding across axes");
    check(fit.translation == FixedPoint{0, -2}, "nearest feasible shift");
    check(fit.left == PlacementEdge{1, -2} && fit.bottom == PlacementEdge{2, -2} &&
              fit.right == PlacementEdge{2, -3} && fit.top == PlacementEdge{1, 6},
          "stable witnesses and signed clearances");
    check(!fit_run({}, viewport) && !fit_run(std::span(run).first(1), viewport), "empty runs");
    const auto exact = fit_run(std::span(run).subspan(1, 1), viewport).value();
    check(exact.overflow == 0 && exact.translation == FixedPoint{2, 0}, "left overhang repaired");
    check(exact.left.clearance == 0 && exact.right.clearance == 7, "touching is allowed");
}

// A box with edges in [-1, 2] needs at most two units of expansion.
// All optimal shifts therefore lie in [-5, 5] on each axis.
void exhaustive() {
    std::vector<GridBox> boxes;
    for (I x = -1; x <= 2; ++x)
        for (I y = -1; y <= 2; ++y)
            for (I r = x; r <= 2; ++r)
                for (I t = y; t <= 2; ++t)
                    boxes.push_back({x, y, r, t});
    for (const auto b : boxes) {
        const std::array run{PlacedBox{GridBox{}, {b.xmin, b.ymin}}, PlacedBox{GridBox{}, {b.xmax, b.ymax}}};
        for (const auto v : boxes) {
            const FixedPoint preferred{3 * v.xmax - b.ymin, b.xmax - 3 * v.ymin};
            const auto fit = fit_run(run, v, preferred).value();
            const auto t = fit.translations;
            check(t.xmin >= -5 && t.ymin >= -5 && t.xmax <= 5 && t.ymax <= 5, "bounds of exhaustive search");
            const auto square = [](I n) { return n * n; };
            I best = high, nearest = high;
            FixedPoint shift;
            for (I x = -5; x <= 5; ++x) {
                for (I y = -5; y <= 5; ++y) {
                    const I loss = std::max<I>({0, v.xmin - (b.xmin + x), v.ymin - (b.ymin + y),
                                                b.xmax + x - v.xmax, b.ymax + y - v.ymax});
                    const bool included = x >= t.xmin && x <= t.xmax && y >= t.ymin && y <= t.ymax;
                    check(included == (static_cast<std::uint64_t>(loss) == fit.overflow), "set of minimizing shifts");
                    const I distance = square(x - preferred.x) + square(y - preferred.y);
                    if (loss < best || (loss == best && distance < nearest)) {
                        best = loss;
                        nearest = distance;
                        shift = {x, y};
                    }
                }
            }
            check(fit.overflow == static_cast<std::uint64_t>(best) && fit.translation == shift, "direct minimizer");
        }
    }
}

void limits() {
    const std::array full{PlacedBox{GridBox{low, low, high, high}, {}}};
    const auto fit = fit_run(full, {}, {low, high}).value();
    check(fit.overflow == (std::uint64_t{1} << 63) && fit.translations == GridBox{0, 0, 1, 1},
          "widest deficit");
    check(fit.translation == FixedPoint{0, 1} && fit.left.clearance == low && fit.top.clearance == low,
          "largest clipping depth");
    const GridBox inverted{0, 2, 0, 1};
    rejects<std::invalid_argument>([&] { (void)fit_run({}, inverted); });
    rejects<std::invalid_argument>([&] { (void)fit_run(std::array{PlacedBox{inverted, {}}}, {}); });
    for (const auto origin : {FixedPoint{1, 0}, FixedPoint{0, -1}})
        rejects<std::overflow_error>([&] { (void)fit_run(std::array{PlacedBox{full[0].box, origin}}, {}); });
    const std::array leftmost{PlacedBox{GridBox{low, 0, low, 0}, {}}};
    rejects<std::overflow_error>([&] { (void)fit_run(leftmost, {}); });
    rejects<std::overflow_error>([&] { (void)fit_run(std::array{PlacedBox{GridBox{}, {}}}, full[0].box.value()); });
}

void slot_budgets() {
    const GridBox frame{-1, -1, 1, 1};
    constexpr std::array<GlyphId, 3> ids{3, 7, 2};
    // All endpoint overruns are at most four, so every better placement
    // has a representative in the [-4,4] square for each slot.
    for (int seed = 0; seed < 625; ++seed) {
        std::array<AtlasBounds, 3> slots;
        std::array<I, 3> stationary{}, shifted{};
        for (int i = 0; i < 3; ++i) {
            const int n = (seed + i * 181) % 625;
            const GridBox ink{-1 - n % 5, -1 - n / 5 % 5, 1 + n / 25 % 5, 1 + n / 125};
            slots[i] = {ids[i], frame, ink};
            const auto cost = [&](I x, I y) {
                return std::max<I>({0, -1 - ink.xmin - x, -1 - ink.ymin - y, ink.xmax + x - 1, ink.ymax + y - 1});
            };
            shifted[i] = stationary[i] = cost(0, 0);
            for (I x = -4; x <= 4; ++x)
                for (I y = -4; y <= 4; ++y)
                    shifted[i] = std::min(shifted[i], cost(x, y));
        }
        for (unsigned k = 0; k <= slots.size(); ++k) {
            I best = high;
            for (unsigned mask = 0; mask < 8; ++mask) {
                if (std::popcount(mask) > static_cast<int>(k))
                    continue;
                I worst = 0;
                for (unsigned i = 0; i < slots.size(); ++i)
                    worst = std::max(worst, mask & (1u << i) ? shifted[i] : stationary[i]);
                best = std::min(best, worst);
            }
            const auto plan = fit_slots(slots, {.max_moves = k});
            check(plan.padding == static_cast<std::uint64_t>(best) && plan.moves.size() <= k, "slot optimum");
            std::size_t next = 0;
            for (std::size_t i = 0; i < slots.size(); ++i) {
                if (stationary[i] <= best)
                    continue;
                const auto &s = plan.moves.at(next++);
                const auto &ink = *slots[i].envelope;
                const auto [x, y] = s.translation;
                check(i == s.index && ids[i] == s.glyph && ink.xmin + x >= -1 - best && ink.ymin + y >= -1 - best &&
                      ink.xmax + x <= 1 + best && ink.ymax + y <= 1 + best, "slot witness");
            }
            check(next == plan.moves.size(), "no unnecessary moves");
        }
    }
    const std::array scaled{AtlasBounds{5, frame, GridBox{-11, -1, 1, 1}}, AtlasBounds{7, {}, {}}};
    const auto pixel = fit_slots(scaled, {.numerator = 1, .denominator = 3});
    check(pixel.padding == 2 && pixel.moves == std::vector<SlotShift>{{0, 5, {1, 0}}}, "negative pixel floor");
    check(fit_slots({}, {}).padding == 0, "empty atlas");
    rejects<std::invalid_argument>([&] { (void)fit_slots(scaled, {.denominator = 0}); });
    rejects<std::invalid_argument>([&] { (void)fit_slots(std::array{AtlasBounds{1, {}, frame}}); });
    const std::array far{AtlasBounds{1, GridBox{low, 0, low, 0}, GridBox{high, 0, high, 0}}};
    check(fit_slots(far, {.max_moves = 0}).padding == std::numeric_limits<std::uint64_t>::max(), "full overrun");
    rejects<std::overflow_error>([&] { (void)fit_slots(far); });
    rejects<std::overflow_error>([&] { (void)fit_slots(far, {.max_moves = 0, .numerator = 2}); });
}

void anchors() {
    using A = BoxAnchor;
    const GridBox a{-10, -4, 7, 5}, b{-8, -7, 10, 7};
    check(anchor_shift(a, b) == Point{Rational(5, 2), Rational(-1, 2)}, "exact center");
    check(anchor_shift(a, b, A::minimum, A::maximum) == Point{2, 2}, "upper left");
    check(anchor_shift(a, b, A::maximum, A::minimum) == Point{3, -3}, "lower right");
    const Rational width = Rational(high) - low;
    check(anchor_shift({low, high, low, high}, {high, low, high, low}) == Point{width, -width},
          "full coordinate range");
    rejects<std::invalid_argument>([&] { (void)anchor_shift(a, {1, 0, -1, 0}); });
    rejects<std::invalid_argument>([&] { (void)anchor_shift(a, b, static_cast<A>(99)); });
}
} // namespace

int main() try {
    run_edges();
    exhaustive();
    limits();
    anchors();
    slot_budgets();
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
