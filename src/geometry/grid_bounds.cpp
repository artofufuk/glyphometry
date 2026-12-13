#include <glyphometry/grid_bounds.hpp>
#include "grid_validation.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>
#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace glyphometry {
namespace {
using I = std::int64_t;
using U = std::uint64_t;
constexpr I limit = I{1} << 45;

#if defined(__SIZEOF_INT128__)
using Product = __uint128_t;
#else
using Product = boost::multiprecision::uint128_t;
#endif

// u and v are the absolute doubled distances from the control to the
// endpoints. At the stationary point the distance from the control is
// uv / (2(u+v)). Round that distance down to round the box outwards.
I inset(U u, U v) {
    const U divisor = 2 * (u + v);
    if ((u | v) <= UINT32_MAX)
        return static_cast<I>(u * v / divisor);
    // u and v are at most 2^47. The quotient is at most 2^45.
    return static_cast<I>(Product{u} * v / divisor);
}

void extend(I &lo, I &hi, I a, I control, I c) {
    // The endpoints are doubled, so even half-grid joins stay exact.
    lo = std::min(lo, std::min(a, c) >> 1);
    hi = std::max(hi, (std::max(a, c) + 1) >> 1);
    const I u = 2 * control - a, v = 2 * control - c;
    if (control > hi && u > 0 && v > 0)
        hi = std::max(hi, control - inset(static_cast<U>(u), static_cast<U>(v)));
    else if (control < lo && u < 0 && v < 0)
        lo = std::min(lo, control + inset(static_cast<U>(-u), static_cast<U>(-v)));
}

void include(GridBox &box, GridBox other) {
    box.xmin = std::min(box.xmin, other.xmin);
    box.ymin = std::min(box.ymin, other.ymin);
    box.xmax = std::max(box.xmax, other.xmax);
    box.ymax = std::max(box.ymax, other.ymax);
}

void record(ClipProfile &result, std::int16_t tick, GridBox box) {
    const auto frame = result.frame.value();
    if (result.envelope)
        include(*result.envelope, box);
    else
        result.envelope = box;
    ClipSides sides{box.xmin<frame.xmin, box.ymin<frame.ymin, box.xmax> frame.xmax, box.ymax> frame.ymax};
    if (sides == ClipSides{})
        return;
    ++result.outside;
    auto &runs = result.runs;
    if (!runs.empty() && runs.back().sides == sides && runs.back().last + 1 == tick)
        runs.back().last = tick;
    else
        runs.push_back({tick, tick, sides});
}

std::size_t width(I n) {
    const U magnitude = n < 0 ? U{0} - static_cast<U>(n) : static_cast<U>(n);
    return std::bit_width(magnitude);
}

} // namespace

void detail::validate_grid(const FixedGlyph &glyph, GridBox frame, const ComparisonBudget &budget) {
    budget.visit(glyph.point_count());
    if (glyph.ends().size() > budget.limits.max_contours)
        throw StopReason::contour_limit;
    auto &stats = budget.stats;
    const auto previous = stats.left_segments;
    stats.max_input_bits = std::max<std::size_t>(
        {stats.max_input_bits, width(frame.xmin), width(frame.xmax), width(frame.ymin), width(frame.ymax), 15, width(glyph.scale())});
    if (stats.max_input_bits > budget.limits.max_coordinate_bits)
        throw StopReason::coordinate_bits;
    // Every off-curve point owns one quadratic. An on-curve point
    // following another owns one line unless the contour is an anchor.
    const auto flags = glyph.flags();
    std::size_t first = 0;
    for (std::size_t last : glyph.ends()) {
        for (std::size_t i = first; i <= last; ++i) {
            const auto prev = i == first ? last : i - 1;
            if (!(flags[i] & 1) || (first != last && (flags[prev] & 1)))
                ++stats.left_segments;
        }
        first = last + 1;
    }
    if (stats.left_segments - previous > budget.limits.max_segments)
        throw StopReason::segment_limit;
}

std::optional<GridBox> control_bounds(std::span<const FixedPoint> points) noexcept {
    if (points.empty())
        return std::nullopt;
#if defined(__aarch64__) && defined(__ARM_NEON)
    // Each vector is an (x,y) pair. Independent accumulators avoid a
    // long dependency chain and keep the two coordinates interleaved.
    static_assert(sizeof(FixedPoint) == sizeof(int64x2_t));
    const auto load = [](const FixedPoint &p) { return std::bit_cast<int64x2_t>(p); };
    const auto lower = [](int64x2_t a, int64x2_t b) { return vbslq_s64(vcltq_s64(a, b), a, b); };
    const auto upper = [](int64x2_t a, int64x2_t b) { return vbslq_s64(vcgtq_s64(a, b), a, b); };
    auto lo = load(points[0]), hi = lo;
    auto lo1 = lo, hi1 = hi, lo2 = lo, hi2 = hi, lo3 = lo, hi3 = hi;
    while (points.size() >= 4) {
        const auto p = load(points[0]), q = load(points[1]), r = load(points[2]), s = load(points[3]);
        lo = lower(lo, p);
        hi = upper(hi, p);
        lo1 = lower(lo1, q);
        hi1 = upper(hi1, q);
        lo2 = lower(lo2, r);
        hi2 = upper(hi2, r);
        lo3 = lower(lo3, s);
        hi3 = upper(hi3, s);
        points = points.subspan(4);
    }
    lo = lower(lower(lo, lo1), lower(lo2, lo3));
    hi = upper(upper(hi, hi1), upper(hi2, hi3));
    for (const auto &p : points) {
        lo = lower(lo, load(p));
        hi = upper(hi, load(p));
    }
    return GridBox{vgetq_lane_s64(lo, 0), vgetq_lane_s64(lo, 1), vgetq_lane_s64(hi, 0), vgetq_lane_s64(hi, 1)};
#else
    const auto [x, y] = points.front();
    GridBox box{x, y, x, y};
    for (const auto &p : points.subspan(1))
        include(box, {p.x, p.y, p.x, p.y});
    return box;
#endif
}

std::optional<GridBox> grid_bounds(std::span<const FixedPoint> points, std::span<const std::uint8_t> flags,
                                   std::span<const unsigned> ends) {
    if (points.size() != flags.size())
        throw std::invalid_argument("Expected one flag per grid point");
    GridBox box{limit, limit, -limit, -limit};
    GridBox hull = box;
    std::size_t first = 0;
    for (std::size_t last : ends) {
        if (last < first || last >= points.size())
            throw std::invalid_argument("Invalid grid contour endpoint");
        if (first == last && (flags[first] & 1)) {
            const auto [x, y] = points[first];
            if (x < -limit || x > limit || y < -limit || y > limit)
                throw Unsupported("Point outside grid arithmetic range");
        } else {
            for (std::size_t i = first; i <= last; ++i) {
                const auto [x, y] = points[i];
                include(hull, {x, y, x, y});
                const bool on = flags[i] & 1;
                include(box, {on ? x : limit, on ? y : limit, on ? x : -limit, on ? y : -limit});
            }
        }
        first = last + 1;
    }
    if (first != points.size())
        throw std::invalid_argument("Grid contours do not cover every point");
    if (hull.xmin > hull.xmax)
        return std::nullopt;
    if (hull.xmin < -limit || hull.xmax > limit || hull.ymin < -limit || hull.ymax > limit)
        throw Unsupported("Point outside grid arithmetic range");
    // If explicit endpoints already enclose all of the controls,
    // convexity gives the tight box without division.
    if (hull == box)
        return box;
    first = 0;
    for (std::size_t last : ends) {
        for (std::size_t i = first; i <= last; ++i) {
            if (flags[i] & 1)
                continue;
            const auto [x, y] = points[i];
            // An implied endpoint outside the box must have an outside
            // neighbour. Its quadratic accounts for that endpoint too.
            if (x >= box.xmin && x <= box.xmax && y >= box.ymin && y <= box.ymax)
                continue;
            const auto endpoint = [&](std::size_t k) {
                const auto p = points[k];
                const auto q = flags[k] & 1 ? p : points[i];
                return FixedPoint{p.x + q.x, p.y + q.y};
            };
            const auto a = endpoint(i == first ? last : i - 1);
            const auto c = endpoint(i == last ? first : i + 1);
            extend(box.xmin, box.xmax, a.x, x, c.x);
            extend(box.ymin, box.ymax, a.y, y, c.y);
        }
        first = last + 1;
    }
    return box;
}

ClipResult clip_profile(const FixedGlyph &glyph, const ClipOptions &options, const ComparisonLimits &limits,
                        std::stop_token stop) {
    const auto frame = options.box.value_or(GridBox{});
    if (options.axis >= glyph.axis_count() || options.first > options.last || frame.xmin > frame.xmax ||
        frame.ymin > frame.ymax || (!options.fixed.empty() && options.fixed.size() != glyph.axis_count()))
        throw std::invalid_argument("Invalid clip axis, interval, frame or fixed coordinates");

    ClipResult result;
    const detail::ComparisonBudget budget{limits, stop, result.stats};
    try {
        detail::validate_grid(glyph, frame, budget);
        auto ticks = options.fixed;
        ticks.resize(glyph.axis_count());
        std::vector<FixedPoint> points(glyph.point_count());
        ClipProfile profile;
        const auto evaluate = [&](std::int16_t tick) {
            budget.visit(glyph.evaluation_work() + points.size() + 1);
            ticks[options.axis] = tick;
            glyph.evaluate(ticks, points);
            ++profile.vertices;
            return grid_bounds(points, glyph.flags(), glyph.ends());
        };
        // Topology is constant. If one trace is empty, every trace is.
        const auto first = evaluate(options.first);
        const auto last = options.first == options.last ? first : evaluate(options.last);
        profile.frame = options.box;
        if (!profile.frame && first) {
            profile.frame = first;
            include(*profile.frame, *last);
        }
        if (first)
            record(profile, options.first, *first);
        for (int i = options.first + 1; i < options.last; ++i)
            if (auto box = evaluate(static_cast<std::int16_t>(i)))
                record(profile, ticks[options.axis], *box);
        if (last && options.last != options.first)
            record(profile, options.last, *last);
        budget.visit();
        result.profile = std::move(profile);
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}

} // namespace glyphometry
