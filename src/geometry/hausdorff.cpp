#include <glyphometry/fast_math.hpp>
#include <glyphometry/glyph_math.hpp>

#include "segment_math.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace glyphometry {

using namespace detail;

namespace {

using boost::multiprecision::cpp_int;

std::size_t count_segments(const Outline &o) {
    std::size_t count = 0;
    for (const auto &c : o.contours)
        for (const auto &s : c) {
            require_segment(s);
            ++count;
        }
    return count;
}

// The largest squared distance of the controls from a point. The curve lies
// in their hull and comes no farther.
Rational spread2(const Segment &s, const Point &from) {
    Rational most = 0;
    for (const auto &p : s)
        most = std::max(most, norm2(minus(p, from)));
    return most;
}

// The same from a chord.
Rational spread2(const Segment &s, const Point &a, const Point &b) {
    Rational most = 0;
    for (const auto &p : s)
        most = std::max(most, closest_on_chord(p, a, b).distance2);
    return most;
}

// Bounds the squared distance between a curve and its chord at equal parameters.
Rational chord_deviation2(const Segment &q) {
    const std::size_t degree = q.size() - 1;
    Rational most = 0;
    for (std::size_t j = 1; j < degree; ++j) {
        const Rational w(j, degree);
        const Point on_chord{q.front().x + (q.back().x - q.front().x) * w,
                             q.front().y + (q.back().y - q.front().y) * w};
        most = std::max(most, norm2(minus(q[j], on_chord)));
    }
    return most;
}

unsigned sqrt_precision(const Rational &tolerance) {
    unsigned bits = 64;
    while (Rational(cpp_int(1), cpp_int(1) << bits) > tolerance / 4)
        bits += 8;
    return bits;
}

// The outline that distances are measured to. Floating point answers choose
// where to look, and every bound is then computed exactly.
class Target {
  public:
    Target(const Outline &outline, const Rational &tolerance)
        : outline_(outline), fast_(outline), tolerance_(tolerance) {}

    std::optional<Nearest> exact(const Point &p) const { return nearest(outline_, p, tolerance_); }

    // Whether a point is certainly nearer than a squared distance.
    bool clearly_nearer(const Point &p, const Rational &distance2) const {
        const auto near = estimate(p);
        const double distance = std::sqrt(distance2.convert_to<double>());
        return near && std::isfinite(near->distance) && std::isfinite(distance) &&
               near->distance + 1e-5 + 1e-5 * distance < distance;
    }

    // An exact point of the outline, close to the query if the estimate is good.
    Point point_near(const Point &p) const {
        const auto near = estimate(p);
        if (const auto *s = near ? segment(*near) : nullptr)
            return evaluate(*s, dyadic(std::isfinite(near->t) ? near->t : 0.0, 20));
        for (const auto &c : outline_.contours)
            if (!c.empty())
                return c.front().front();
        return {};
    }

    // An upper bound of the squared distance for a piece whose ends are nearest
    // to one segment, by the part of it between them.
    std::optional<Rational> along_one_segment(const Segment &piece) const {
        const auto first = estimate(piece.front()), last = estimate(piece.back());
        if (!first || !last || first->contour != last->contour || first->segment != last->segment)
            return std::nullopt;
        const auto *s = segment(*first);
        if (!s)
            return std::nullopt;
        if (s->size() == 2)
            return spread2(piece, s->front(), s->back());
        if (!std::isfinite(first->t) || !std::isfinite(last->t))
            return std::nullopt;
        const Rational lo = dyadic(std::min(first->t, last->t), 16), hi = dyadic(std::max(first->t, last->t), 16);
        if (lo >= hi)
            return std::nullopt;
        const auto part = subsegment(*s, lo, hi);
        const Rational sum = sqrt_bounds(spread2(piece, part.front(), part.back()), 32).second +
                             sqrt_bounds(chord_deviation2(part), 32).second;
        return sum * sum;
    }

  private:
    const Outline &outline_;
    FastOutline fast_;
    Rational tolerance_;

    std::optional<FastNearest> estimate(const Point &p) const {
        return fast_.nearest(p.x.convert_to<double>(), p.y.convert_to<double>());
    }

    const Segment *segment(const FastNearest &near) const {
        if (near.contour >= outline_.contours.size() || near.segment >= outline_.contours[near.contour].size())
            return nullptr;
        return &outline_.contours[near.contour][near.segment];
    }

    static Rational dyadic(double t, unsigned bits) {
        const long long one = 1LL << bits;
        return {std::clamp<long long>(std::llround(std::clamp(t, 0.0, 1.0) * static_cast<double>(one)), 0, one), one};
    }
};

// Branch and bound for the point of an outline that is farthest from the
// target. Certified distances of points are lower bounds and the bounds of
// whole pieces are upper bounds.
class FarthestSearch {
  public:
    FarthestSearch(const Outline &from, const Outline &to, const Rational &tolerance)
        : from_(from), to_(to), target_(to, tolerance / 8), tolerance_(tolerance) {}

    HausdorffResult run() {
        // The very first point always sets the witness.
        for (std::size_t c = 0; c < from_.contours.size(); ++c)
            for (std::size_t i = 0; i < from_.contours[c].size(); ++i) {
                offer(c, i, 0, from_.contours[c][i].front());
                offer(c, i, 1, from_.contours[c][i].back());
            }
        for (std::size_t c = 0; c < from_.contours.size(); ++c)
            for (std::size_t i = 0; i < from_.contours[c].size(); ++i)
                if (!in_target(from_.contours[c][i]))
                    push(c, i, 0, 1, from_.contours[c][i]);
        refine();
        return result();
    }

  private:
    struct Witness {
        std::size_t contour, segment;
        Rational t;
        Point point;
        Rational lower2, upper2;
    };
    struct Piece {
        Rational upper2;
        std::size_t contour, segment;
        Rational lo, hi;
        Segment controls;
        bool operator<(const Piece &other) const { return upper2 < other.upper2; } // the farthest on top
    };

    const Outline &from_, &to_;
    Target target_;
    Rational tolerance_;
    std::optional<Witness> best_;
    std::vector<Piece> heap_;

    void offer(std::size_t contour, std::size_t segment, const Rational &t, const Point &p) {
        if (best_ && target_.clearly_nearer(p, best_->lower2))
            return;
        const auto near = target_.exact(p);
        if (!near)
            return;
        if (!best_ || near->distance2_lower > best_->lower2 ||
            (near->distance2_lower == best_->lower2 && near->distance2_upper < best_->upper2))
            best_ = Witness{contour, segment, t, p, near->distance2_lower, near->distance2_upper};
    }

    // A segment that the target shares is at distance zero.
    bool in_target(const Segment &s) const {
        const auto turned = reversed(s);
        return std::any_of(to_.contours.begin(), to_.contours.end(), [&](const Contour &c) {
            return std::any_of(c.begin(), c.end(), [&](const Segment &q) { return s == q || turned == q; });
        });
    }

    Rational upper_bound(const Segment &s, const Rational &width) const {
        const Point middle = midpoint(s.front(), s.back());
        Rational upper = spread2(s, target_.point_near(s.front()));
        upper = std::min(upper, spread2(s, target_.point_near(s.back())));
        upper = std::min(upper, spread2(s, target_.point_near(middle)));
        if (const auto along = target_.along_one_segment(s))
            upper = std::min(upper, *along);
        // An exact nearest point costs more and pays off once pieces are short.
        if (width < Rational(1, 1 << 14) && upper > best_->lower2)
            if (const auto near = target_.exact(middle))
                upper = std::min(upper, spread2(s, near->point));
        return upper;
    }

    void push(std::size_t contour, std::size_t segment, const Rational &lo, const Rational &hi, Segment controls) {
        const Rational upper = upper_bound(controls, hi - lo);
        if (upper <= best_->lower2)
            return;
        heap_.push_back({upper, contour, segment, lo, hi, std::move(controls)});
        std::push_heap(heap_.begin(), heap_.end());
    }

    void refine() {
        constexpr std::size_t max_steps = 50'000, max_pieces = 60'000;
        const Rational half2 = tolerance_ * tolerance_ / 4;
        for (std::size_t steps = 0; !heap_.empty() && steps < max_steps && heap_.size() < max_pieces; ++steps) {
            // sqrt(U) - sqrt(L) is within half the tolerance if U - L is within
            // its square or, for a positive L, within 2 sqrt(L) times it.
            const Rational &lower = best_->lower2, gap = heap_.front().upper2 - lower;
            if (gap <= half2 || (lower > 0 && gap * gap <= 4 * lower * half2))
                return;
            std::pop_heap(heap_.begin(), heap_.end());
            const auto piece = std::move(heap_.back());
            heap_.pop_back();
            const Rational middle = (piece.lo + piece.hi) / 2;
            auto [left, right] = split(piece.controls, Rational(1, 2));
            offer(piece.contour, piece.segment, middle, left.back());
            push(piece.contour, piece.segment, piece.lo, middle, std::move(left));
            push(piece.contour, piece.segment, middle, piece.hi, std::move(right));
        }
    }

    HausdorffResult result() const {
        const auto &w = *best_;
        const Rational upper2 = heap_.empty() ? w.upper2 : std::max(w.upper2, heap_.front().upper2);
        const auto bits = sqrt_precision(tolerance_);
        return {w.contour, w.segment, w.t, w.point, false, w.lower2, upper2,
                sqrt_bounds(w.lower2, bits).first, sqrt_bounds(upper2, bits).second};
    }
};

} // namespace

std::optional<HausdorffResult> directed_hausdorff(const Outline &a, const Outline &b, const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Hausdorff tolerance must be positive");
    const auto count_a = count_segments(a), count_b = count_segments(b);
    if (count_a == 0 || count_b == 0)
        return std::nullopt;
    return FarthestSearch(a, b, tolerance).run();
}

std::optional<HausdorffResult> hausdorff_distance(const Outline &a, const Outline &b, const Rational &tolerance) {
    const auto ab = directed_hausdorff(a, b, tolerance);
    const auto ba = directed_hausdorff(b, a, tolerance);
    if (!ab || !ba)
        return std::nullopt;
    auto result = ba->distance2_lower > ab->distance2_lower ? *ba : *ab;
    result.from_b = ba->distance2_lower > ab->distance2_lower;
    result.distance2_lower = std::max(ab->distance2_lower, ba->distance2_lower);
    result.distance2_upper = std::max(ab->distance2_upper, ba->distance2_upper);
    result.lower = std::max(ab->lower, ba->lower);
    result.upper = std::max(ab->upper, ba->upper);
    return result;
}

} // namespace glyphometry
