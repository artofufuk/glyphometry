#include <glyphometry/glyph_math.hpp>

#include "segment_math.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace glyphometry {

using namespace detail;

std::optional<bool> contains(const Outline &outline, const Point &point) {
    const auto w = winding_at(outline, point);
    if (!w)
        return std::nullopt;
    return *w != 0;
}

std::optional<Nearest> nearest(const Outline &o, const Point &q, const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Nearest point tolerance must be positive");
    struct Piece {
        Rational lower;
        std::size_t contour, segment;
        Rational lo, hi;
        Segment controls;
    };
    // A lower bound for a piece: the squared distance from q to the convex
    // hull of its controls. The hull is covered by the triangles of control
    // triples, and its boundary by the chords between control pairs.
    const auto hull_distance2 = [&](const Segment &s) {
        for (std::size_t i = 0; i < s.size(); ++i)
            for (std::size_t j = i + 1; j < s.size(); ++j)
                for (std::size_t k = j + 1; k < s.size(); ++k) {
                    // A triangle of collinear controls has no interior. The
                    // sign test below would accept any q on their line, even
                    // far outside the controls, and pin the bound at zero;
                    // the chords cover such a triangle instead.
                    if (cross(minus(s[j], s[i]), minus(s[k], s[i])) == 0)
                        continue;
                    const Rational a = cross(minus(s[j], s[i]), minus(q, s[i]));
                    const Rational b = cross(minus(s[k], s[j]), minus(q, s[j]));
                    const Rational c = cross(minus(s[i], s[k]), minus(q, s[k]));
                    if ((a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0))
                        return Rational(0);
                }
        Rational best = norm2(minus(q, s[0]));
        for (std::size_t i = 0; i < s.size(); ++i)
            for (std::size_t j = i + 1; j < s.size(); ++j)
                best = std::min(best, closest_on_chord(q, s[i], s[j]).distance2);
        return best;
    };
    const auto later = [](const Piece &a, const Piece &b) { return a.lower > b.lower; };
    std::vector<Piece> heap;
    std::optional<Nearest> best;
    const auto offer = [&](std::size_t ci, std::size_t si, const Rational &t, const Point &p) {
        const Rational d = norm2(minus(p, q));
        if (!best || d < best->distance2_upper)
            best = Nearest{ci, si, t, p, 0, d};
    };
    for (std::size_t ci = 0; ci < o.contours.size(); ++ci)
        for (std::size_t si = 0; si < o.contours[ci].size(); ++si) {
            const auto &s = o.contours[ci][si];
            require_segment(s);
            offer(ci, si, 0, s.front());
            offer(ci, si, 1, s.back());
            if (s.size() == 2) {
                // A line is settled by its exact projection.
                const auto near = closest_on_chord(q, s[0], s[1]);
                offer(ci, si, near.t, near.point);
                continue;
            }
            heap.push_back({hull_distance2(s), ci, si, 0, 1, s});
            std::push_heap(heap.begin(), heap.end(), later);
        }
    if (!best)
        return std::nullopt;
    const Rational slack = tolerance * tolerance;
    for (std::size_t steps = 0; !heap.empty() && steps < 100000 && heap.size() < 50000; ++steps) {
        std::pop_heap(heap.begin(), heap.end(), later);
        Piece p = std::move(heap.back());
        heap.pop_back();
        // Every remaining piece is at least p.lower away, and
        // sqrt(U) - sqrt(L) <= sqrt(U - L) <= tolerance.
        if (best->distance2_upper - p.lower <= slack) {
            best->distance2_lower = std::min(p.lower, best->distance2_upper);
            return best;
        }
        const Rational mid = (p.lo + p.hi) / 2;
        auto [l, r] = split(p.controls, Rational(1, 2));
        offer(p.contour, p.segment, mid, l.back());
        for (auto &[seg, lo, hi] : {std::tuple{l, p.lo, mid}, std::tuple{r, mid, p.hi}}) {
            const Rational lower = hull_distance2(seg);
            if (lower < best->distance2_upper) {
                heap.push_back({lower, p.contour, p.segment, lo, hi, seg});
                std::push_heap(heap.begin(), heap.end(), later);
            }
        }
    }
    // Budget reached or nothing left: every remaining piece is at least as
    // far as the smallest lower bound, so the interval stays valid.
    best->distance2_lower = heap.empty() ? best->distance2_upper : std::min(best->distance2_upper, heap.front().lower);
    return best;
}

} // namespace glyphometry
