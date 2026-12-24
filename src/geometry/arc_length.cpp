#include <glyphometry/glyph_math.hpp>

#include "segment_math.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <vector>

namespace glyphometry {

using namespace detail;

namespace {

LengthInterval distance(const Point &a, const Point &b) {
    const auto [lower, upper] = sqrt_bounds(norm2(minus(b, a)), 64);
    return {lower, upper};
}

// The work budget is shared across a whole query. Every unrefined piece
// still contributes its chord and control polygon, including pending siblings.
constexpr std::size_t max_length_splits = 65536;

void length(const Segment &s, const Rational &budget, unsigned depth, LengthInterval &sum,
            std::size_t &splits) {
    const auto chord = distance(s.front(), s.back());
    LengthInterval polygon{0, 0};
    for (std::size_t i = 0; i + 1 < s.size(); ++i) {
        const auto r = distance(s[i], s[i + 1]);
        polygon.lower += r.lower;
        polygon.upper += r.upper;
    }
    if (s.size() == 2 || polygon.upper - chord.lower <= budget || depth >= 24 || splits == 0) {
        sum.lower += chord.lower;
        sum.upper += s.size() == 2 ? chord.upper : polygon.upper;
        return;
    }
    --splits;
    const auto [l, r] = split(s, Rational(1, 2));
    length(l, budget / 2, depth + 1, sum, splits);
    length(r, budget / 2, depth + 1, sum, splits);
}

} // namespace

LengthInterval arc_length(const Segment &s, const Rational &tolerance) {
    require_segment(s);
    if (tolerance <= 0)
        throw std::invalid_argument("Length tolerance must be positive");
    LengthInterval sum;
    auto splits = max_length_splits;
    length(s, tolerance / 2, 0, sum, splits);
    return sum;
}

LengthInterval arc_length(const Outline &o, const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Length tolerance must be positive");
    auto splits = max_length_splits;
    std::size_t n = 0;
    for (const auto &c : o.contours)
        n += c.size();
    LengthInterval sum;
    for (const auto &c : o.contours)
        for (const auto &s : c) {
            require_segment(s);
            length(s, tolerance / n / 2, 0, sum, splits);
        }
    return sum;
}

std::optional<std::array<Rational, 2>> parameter_at_arc_length(const Segment &segment,
                                                               const Rational &target_length,
                                                               const Rational &tolerance) {
    require_segment(segment);
    if (tolerance <= 0)
        throw std::invalid_argument("Tolerance must be positive");
    if (target_length < 0)
        return std::nullopt;
    if (target_length == 0)
        return std::array<Rational, 2>{Rational(0), Rational(0)};

    using Interval = std::array<Rational, 2>;
    Rational lo = 0, hi = 1;
    if (segment.size() == 2) {
        // Compare squared lengths exactly, even for irrational line lengths.
        const Rational d2 = norm2(minus(segment.back(), segment.front()));
        const Rational target2 = target_length * target_length;
        if (target2 > d2) return std::nullopt;
        if (target2 == d2) return Interval{1, 1};
        for (unsigned i = 0; i < 512 && hi - lo > tolerance; ++i) {
            const Rational mid = (lo + hi) / 2;
            const Rational m2 = mid * mid * d2;
            if (m2 == target2) return Interval{mid, mid};
            (m2 < target2 ? lo : hi) = mid;
        }
        if (hi - lo > tolerance) return std::nullopt;
        return Interval{lo, hi};
    }

    auto splits = max_length_splits;
    Rational error = std::min<Rational>(target_length / 16, Rational(1, 1024));
    // First prove existence. A target inside a length enclosure might
    // still exceed the actual length.
    for (;;) {
        LengthInterval total;
        length(segment, error, 0, total, splits);
        if (target_length > total.upper) return std::nullopt;
        if (target_length <= total.lower) break;
        if (!splits || total.upper - total.lower > 2 * error) return std::nullopt;
        error /= 4;
    }

    // Two probes allow progress even when one is exactly the inverse.
    // Only a proved inequality may discard part of the parameter range.
    for (unsigned i = 0; i < 256 && hi - lo > tolerance; ++i) {
        const Rational third = (hi - lo) / 3;
        bool reduced = false;
        for (const auto &t : Interval{lo + third, hi - third}) {
            LengthInterval prefix;
            length(split(segment, t).first, error, 0, prefix, splits);
            if (prefix.upper <= target_length) {
                lo = t;
                reduced = true;
            }
            if (prefix.lower >= target_length) {
                hi = t;
                reduced = true;
                break;
            }
        }
        if (!reduced) {
            if (!splits) return std::nullopt;
            error /= 4;
        }
    }
    if (hi - lo > tolerance) return std::nullopt;
    return Interval{lo, hi};
}

std::vector<Point> sample_by_arc_length(const Contour &contour, std::size_t count,
                                        const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Tolerance must be positive");
    std::vector<Point> pts;
    if (contour.empty() || count == 0)
        return pts;

    std::vector<Rational> seg_lengths;
    seg_lengths.reserve(contour.size());
    Rational total = 0;
    const Rational len_tol = std::min(tolerance, Rational(1, 256));
    for (const auto &s : contour) {
        require_segment(s);
        const auto li = arc_length(s, len_tol);
        const Rational l = (li.lower + li.upper) / 2;
        seg_lengths.push_back(l);
        total += l;
    }

    pts.reserve(count);
    pts.push_back(contour.front().front());
    if (count == 1 || total == 0)
        return pts;

    std::size_t seg_idx = 0;
    Rational accum = 0;
    for (std::size_t k = 1; k < count; ++k) {
        const Rational target = total * Rational(k, count);
        while (seg_idx + 1 < contour.size() && accum + seg_lengths[seg_idx] < target) {
            accum += seg_lengths[seg_idx];
            ++seg_idx;
        }
        const Rational local_s = std::max<Rational>(0, target - accum);
        if (const auto t_iv = parameter_at_arc_length(contour[seg_idx], local_s, tolerance)) {
            pts.push_back(evaluate(contour[seg_idx], ((*t_iv)[0] + (*t_iv)[1]) / 2));
        } else {
            pts.push_back(contour[seg_idx].back());
        }
    }
    return pts;
}

} // namespace glyphometry
