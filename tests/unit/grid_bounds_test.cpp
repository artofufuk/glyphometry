#include "../fixtures/variable_font.hpp"
#include "glyf.hpp"
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/grid_bounds.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>

namespace {
using namespace glyphometry;
using I = std::int64_t;
constexpr I limit = I{1} << 45;

void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

template <class Exception = std::invalid_argument, class F> void rejects(F f) {
    try {
        f();
    } catch (const Exception &) {
        return;
    }
    throw std::runtime_error("expected rejection");
}

void compare(std::span<const FixedPoint> p, std::span<const std::uint8_t> flags, std::span<const unsigned> ends) {
    const auto result = grid_bounds(p, flags, ends);
    sfnt::SimpleGlyph raw;
    raw.ends.assign(ends.begin(), ends.end());
    raw.flags.assign(flags.begin(), flags.end());
    for (const auto &v : p)
        raw.points.push_back({v.x, v.y});
    Outline outline;
    sfnt::append_contours(raw, outline.contours, true);
    const auto exact = bounds(outline);
    require(result.has_value() == exact.has_value(), "empty trace");
    if (!result)
        return;
    const auto lower = [](I n, const Rational &x) { return n <= x && x < n + 1; };
    const auto upper = [](I n, const Rational &x) { return n - 1 < x && x <= n; };
    require(exact->exact && lower(result->xmin, exact->xmin) && lower(result->ymin, exact->ymin) &&
                upper(result->xmax, exact->xmax) && upper(result->ymax, exact->ymax),
            "rational extrema disagree");
}

void topology() {
    std::mt19937 random(427);
    for (unsigned bits = 0; bits < 32; ++bits) {
        for (unsigned k = 0; k < 16; ++k) {
            const auto coord = [&]() -> I {
                const I value = static_cast<I>(random() % 1025) - 512;
                return k % 2 ? value : value * (I{1} << 36);
            };
            std::array<FixedPoint, 5> p{};
            std::array<std::uint8_t, 5> flags{};
            for (unsigned i = 0; i < 5; ++i) {
                p[i] = {coord(), coord()};
                flags[i] = static_cast<std::uint8_t>(0xfe | (bits >> i));
            }
            compare(p, flags, std::array{4u});
            compare(p, flags, std::array{0u, 2u, 4u});
            const auto original = grid_bounds(p, flags, std::array{4u});
            std::reverse(p.begin(), p.end());
            std::reverse(flags.begin(), flags.end());
            for (int i = 0; i < 5; ++i) {
                std::rotate(p.begin(), p.begin() + 1, p.end());
                std::rotate(flags.begin(), flags.begin() + 1, flags.end());
                require(grid_bounds(p, flags, std::array{4u}) == original, "rotation or reversal changed box");
            }
        }
    }
}

void arithmetic() {
    const std::array<std::uint8_t, 3> flags{1, 0, 1};
    const std::array ends{2u};
    const I n = I{1} << 22, base = I{1} << 43;
    // At d=1 the peak exceeds base by 1/(n*n+2*n), invisible in binary64.
    for (int d : {-1, 0, 1}) {
        const I tail = base - n * n + d;
        const std::array p{FixedPoint{base - 1, 1 - base}, FixedPoint{base + n, -base - n}, FixedPoint{tail, -tail}};
        const auto box = grid_bounds(p, flags, ends).value();
        require(box.xmax == base + (d > 0) && box.ymin == -base - (d > 0), "sub-grid overshoot");
        compare(p, flags, ends);
    }
    const std::array p{FixedPoint{-limit, limit}, FixedPoint{limit, -limit}, FixedPoint{-limit, limit}};
    require(grid_bounds(p, flags, ends) == GridBox{-limit, 0, 0, limit}, "wide multiply");
    require(!grid_bounds({}, {}, {}), "empty contours");
    require(!grid_bounds(std::span(p).first(1), std::span(flags).first(1), std::array{0u}), "isolated anchor");
    rejects([&] { (void)grid_bounds(p, flags, {}); });
    rejects([&] { (void)grid_bounds(p, flags, std::array{0u, 0u, 2u}); });
    rejects([&] { (void)grid_bounds(p, flags, std::array{3u}); });
    rejects([&] { (void)grid_bounds(p, {}, ends); });
    for (I bad : {limit + 1, -limit - 1, std::numeric_limits<I>::min(), std::numeric_limits<I>::max()}) {
        auto invalid = p;
        invalid[2].x = bad;
        rejects<Unsupported>([&] { (void)grid_bounds(invalid, flags, ends); });
    }
}

void clipping() {
    const VariableFont font(fixtures::variable_font());
    const FixedGlyph stem(font.glyph(1));
    ClipOptions q{0, 0, 16384, {}, GridBox{40 * 64, 0, 290 * 64, 500 * 64}};
    const auto full = clip_profile(stem, q);
    const auto &p = full.profile.value();
    require(p.frame == q.box && p.envelope == GridBox{40 * 64, 0, 340 * 64, 500 * 64}, "envelope");
    require(p.vertices == 16385 && p.outside == 8191 &&
                p.runs == std::vector<ClipRun>{{8194, 16384, {false, false, true, false}}},
            "rounded crossing");
    const auto stopped = [&](ComparisonLimits limits, StopReason reason, std::stop_token stop = {}) {
        const auto result = clip_profile(stem, q, limits, stop);
        require(!result.profile && result.stop_reason == reason, "partial scan escaped");
    };
    stopped({.max_work = full.stats.work - 1}, StopReason::work_limit);
    stopped({.max_segments = 4}, StopReason::segment_limit);
    stopped({.max_contours = 0}, StopReason::contour_limit);
    stopped({.max_coordinate_bits = 14}, StopReason::coordinate_bits);
    std::stop_source cancel;
    cancel.request_stop();
    stopped({}, StopReason::cancelled, cancel.get_token());
    q.box.reset();
    const auto empty = clip_profile(FixedGlyph(font.glyph(0)), q).profile.value();
    require(!empty.frame && !empty.envelope && !empty.outside && empty.vertices == 16385, "empty glyph");
    q.first = q.last;
    const auto single = clip_profile(stem, q).profile.value();
    require(single.vertices == 1 && single.frame == single.envelope && !single.outside, "single tick");
    q.last = 0;
    rejects([&] { (void)clip_profile(stem, q); });
    q.first = 0;
    q.box = GridBox{5, 0, 4, 0};
    rejects([&] { (void)clip_profile(stem, q); });
    q.box.reset();
    q.fixed = {0};
    rejects([&] { (void)clip_profile(stem, q); });
}
} // namespace

int main() try {
    topology();
    arithmetic();
    clipping();
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
