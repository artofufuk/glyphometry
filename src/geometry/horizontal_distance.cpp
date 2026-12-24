#include "horizontal_distance.hpp"

#include "bezier_split.hpp"
#include "segment_math.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace glyphometry {

using namespace detail;

namespace {

// Minimum x of conv(s) \cap {y = y0}, and maximum x of conv(s) \cap {y = y0}.
std::pair<Rational, Rational> conv_x_bounds_at_y(const Segment &s, const Rational &y0) {
    bool has = false;
    Rational lo{}, hi{};
    const auto include = [&](const Rational &x) {
        if (!has) {
            lo = hi = x;
            has = true;
        } else {
            lo = std::min(lo, x);
            hi = std::max(hi, x);
        }
    };
    for (const auto &p : s) {
        if (p.y == y0)
            include(p.x);
    }
    for (std::size_t i = 0; i < s.size(); ++i) {
        for (std::size_t j = i + 1; j < s.size(); ++j) {
            if ((s[i].y < y0 && s[j].y > y0) || (s[j].y < y0 && s[i].y > y0)) {
                const Rational dy = s[j].y - s[i].y;
                include(s[i].x + (s[j].x - s[i].x) * (y0 - s[i].y) / dy);
            }
        }
    }
    return {lo, hi};
}

// Midpoint bisection alone never reaches a non-dyadic isolated tangency.
// Split at rational interior extrema of the height, or of x for a flat
// segment. Irrational roots stay inside the ordinary hull search.
std::vector<Rational> rational_turns(const Segment &s, Rational Point::*axis) {
    if (s.size() == 2)
        return {};
    const auto [lo, hi] = std::minmax(s.front().*axis, s.back().*axis);
    if (std::all_of(s.begin() + 1, s.end() - 1,
                    [&](const Point &p) { return lo <= p.*axis && p.*axis <= hi; }))
        return {};

    // Bernstein derivative divided by the degree, in the power basis.
    const Rational c = s[1].*axis - s[0].*axis;
    const Rational d = s[2].*axis - s[1].*axis;
    const Rational b = (s.size() - 2) * (d - c);
    const Rational a = s.size() == 4 ? Rational(c - 2 * d + s[3].*axis - s[2].*axis) : Rational(0);
    std::vector<Rational> cuts;
    const auto add = [&](const Rational &t) {
        if (t > 0 && t < 1)
            cuts.push_back(t);
    };
    if (a == 0) {
        if (b != 0)
            add(-c / b);
    } else {
        const auto root = exact_sqrt(b * b - 4 * a * c);
        if (root && *root != 0) {
            add((-b - *root) / (2 * a));
            add((-b + *root) / (2 * a));
            std::sort(cuts.begin(), cuts.end());
        }
    }
    return cuts;
}

struct HorizontalArc {
    Segment segment;
    Box box;
};

std::vector<HorizontalArc> horizontal_arcs(const Outline &outline, std::size_t count) {
    std::vector<HorizontalArc> arcs;
    arcs.reserve(count);
    for (const auto &contour : outline.contours) {
        for (const auto &s : contour) {
            const auto box = control_box(s);
            const auto cuts = rational_turns(s, box.ymin == box.ymax ? &Point::x : &Point::y);
            if (cuts.empty()) {
                arcs.push_back({s, box});
                continue;
            }
            for (auto &piece : split_at(s, cuts)) {
                const auto bounds = control_box(piece);
                arcs.push_back({std::move(piece), bounds});
            }
        }
    }
    return arcs;
}

// At a hull extremum a non-flat curve can only attain the height at
// an endpoint: every Bernstein weight is positive in the open interval.
std::optional<Rational> boundary_x(const Segment &s, const Box &box, const Rational &y, bool maximum) {
    if (box.ymin == box.ymax)
        return maximum ? box.xmax : box.xmin;
    const auto &a = s.front(), &b = s.back();
    if (a.y == y && b.y == y)
        return maximum ? std::max(a.x, b.x) : std::min(a.x, b.x);
    if (a.y == y)
        return a.x;
    if (b.y == y)
        return b.x;
    return std::nullopt;
}

// Minimum horizontal gap on the y = 0 slice of the hull difference.
std::optional<Rational> minkowski_horizontal_lower(const Segment &sa, const Box &a, const Segment &sb, const Box &b) {
    if (a.ymax < b.ymin || b.ymax < a.ymin)
        return std::nullopt;
    if (a.ymax == b.ymin || b.ymax == a.ymin) {
        const auto &y = std::max(a.ymin, b.ymin);
        const auto left = boundary_x(sa, a, y, true);
        const auto right = boundary_x(sb, b, y, false);
        if (!left || !right)
            return std::nullopt;
        return *right - *left;
    }
    std::vector<Point> diff;
    diff.reserve(sa.size() * sb.size());
    for (const auto &pa : sa)
        for (const auto &pb : sb)
            diff.push_back(minus(pb, pa));

    bool has_lower = false;
    Rational lower{};
    const auto include = [&](const Rational &x) {
        lower = has_lower ? std::min(lower, x) : x;
        has_lower = true;
    };
    for (const auto &u : diff) {
        if (u.y == 0)
            include(u.x);
    }
    for (const auto &u : diff) {
        if (u.y >= 0)
            continue;
        for (const auto &v : diff) {
            if (v.y <= 0)
                continue;
            include((v.y * u.x - u.y * v.x) / (v.y - u.y));
        }
    }
    return lower;
}

// The larger score is halved first: the height plus how far x strays from an
// even walk along the chord.
Rational split_score(const Segment &s) {
    Rational x_dev = 0;
    const std::size_t n = s.size() - 1;
    for (std::size_t k = 1; k < n; ++k) {
        const Rational w(k, n);
        const Rational chord_x = s.front().x + (s.back().x - s.front().x) * w;
        x_dev = std::max(x_dev, absolute(s[k].x - chord_x));
    }
    const auto box = control_box(s);
    return box.ymax - box.ymin + x_dev;
}

// Branch and bound over pairs of arcs that share a height. The gap at a
// height is an upper bound and the gap of the control hulls a lower bound.
class HorizontalSearch {
  public:
    HorizontalSearch(const Rational &tolerance, std::stop_token stop) : tolerance_(tolerance), stop_(std::move(stop)) {}

    void checkpoint() const {
        if (stop_.stop_requested())
            throw std::runtime_error("Horizontal distance cancelled");
    }

    std::optional<HorizontalDistance> run(std::vector<HorizontalArc> left, std::vector<HorizontalArc> right) {
        collect(std::move(left), std::move(right));
        refine();
        if (!best_)
            return std::nullopt;
        best_->lower = heap_.empty() ? best_->upper : std::min(best_->upper, heap_.front().lower);
        if (unexplored_)
            best_->lower = std::min(best_->lower, *unexplored_);
        return best_;
    }

  private:
    struct Pair {
        Rational lower;
        Segment left, right;
        unsigned depth = 0;
        bool operator<(const Pair &other) const { return lower > other.lower; } // the nearest on top
    };
    static constexpr std::size_t max_active = 60'000, max_steps = 100'000, max_pairs = 2'000'000;
    static constexpr unsigned max_depth = 192;

    Rational tolerance_;
    std::stop_token stop_;
    std::optional<HorizontalDistance> best_;
    std::optional<Rational> unexplored_; // the least bound of pairs that were left out
    std::vector<Pair> heap_;

    bool beaten(const Rational &lower) const { return best_ && lower >= best_->upper; }

    void leave_out(const Rational &lower) {
        if (!unexplored_ || lower < *unexplored_)
            unexplored_ = lower;
    }

    // The gap between the curves at a height that both reach.
    void offer(const Segment &left, const Segment &right, const Rational &y) {
        Rational x_left = conv_x_bounds_at_y(left, y).first;
        Rational x_right = conv_x_bounds_at_y(right, y).second;
        for (const auto &end : {left.front(), left.back()})
            if (end.y == y)
                x_left = std::max(x_left, end.x);
        for (const auto &end : {right.front(), right.back()})
            if (end.y == y)
                x_right = std::min(x_right, end.x);
        const Rational gap = x_right - x_left;
        if (!best_ || gap < best_->upper)
            best_ = HorizontalDistance{0, gap, y};
    }

    // Both curves pass every height between their ends.
    void offer_common_heights(const Segment &left, const Segment &right) {
        const auto [left_low, left_high] = std::minmax(left.front().y, left.back().y);
        const auto [right_low, right_high] = std::minmax(right.front().y, right.back().y);
        const Rational low = std::max(left_low, right_low), high = std::min(left_high, right_high);
        if (low > high)
            return;
        offer(left, right, low);
        if (high > low) {
            offer(left, right, high);
            offer(left, right, (low + high) / 2);
        }
    }

    void collect(std::vector<HorizontalArc> lhs, std::vector<HorizontalArc> rhs) {
        // The box gap bounds all remaining pairs in each row. The first
        // column gives the corresponding bound over all remaining rows.
        std::sort(lhs.begin(), lhs.end(), [](const auto &a, const auto &b) { return a.box.xmax > b.box.xmax; });
        std::sort(rhs.begin(), rhs.end(), [](const auto &a, const auto &b) { return a.box.xmin < b.box.xmin; });
        std::size_t visited = 0;
        for (const auto &a : lhs) {
            const Rational row_bound = rhs.front().box.xmin - a.box.xmax;
            if (beaten(row_bound))
                break;
            for (const auto &b : rhs) {
                if ((visited & 63u) == 0)
                    checkpoint();
                if (visited == max_pairs)
                    break;
                ++visited;
                if (beaten(b.box.xmin - a.box.xmax))
                    break;
                const auto lower = minkowski_horizontal_lower(a.segment, a.box, b.segment, b.box);
                if (!lower || beaten(*lower))
                    continue;
                offer_common_heights(a.segment, b.segment);
                if (beaten(*lower))
                    continue;
                if (heap_.size() < max_active)
                    heap_.push_back({*lower, a.segment, b.segment});
                else
                    leave_out(*lower);
            }
            if (visited == max_pairs) {
                leave_out(row_bound);
                break;
            }
        }
        std::erase_if(heap_, [&](const Pair &p) { return beaten(p.lower); });
        std::make_heap(heap_.begin(), heap_.end());
    }

    void push(Segment left, Segment right, unsigned depth) {
        const auto lower = minkowski_horizontal_lower(left, control_box(left), right, control_box(right));
        if (!lower || beaten(*lower))
            return;
        offer_common_heights(left, right);
        if (beaten(*lower))
            return;
        heap_.push_back({*lower, std::move(left), std::move(right), depth});
        std::push_heap(heap_.begin(), heap_.end());
    }

    void refine() {
        for (std::size_t steps = 0; !heap_.empty() && steps < max_steps && heap_.size() < max_active; ++steps) {
            checkpoint();
            if (best_ && best_->upper - heap_.front().lower <= tolerance_)
                return;
            std::pop_heap(heap_.begin(), heap_.end());
            auto pair = std::move(heap_.back());
            heap_.pop_back();
            if (pair.depth == max_depth) {
                leave_out(pair.lower);
                continue;
            }
            const unsigned depth = pair.depth + 1;
            if (split_score(pair.left) >= split_score(pair.right)) {
                auto [low, high] = halves(std::move(pair.left));
                push(std::move(low), pair.right, depth);
                push(std::move(high), std::move(pair.right), depth);
            } else {
                auto [low, high] = halves(std::move(pair.right));
                push(pair.left, std::move(low), depth);
                push(std::move(pair.left), std::move(high), depth);
            }
        }
    }
};

std::size_t count_segments(const Outline &outline) {
    std::size_t count = 0;
    for (const auto &contour : outline.contours)
        for (const auto &s : contour) {
            require_segment(s);
            ++count;
        }
    return count;
}

} // namespace

std::optional<HorizontalDistance> horizontal_distance(const Outline &left, const Outline &right,
                                                      const Rational &tolerance) {
    return detail::horizontal_distance(left, right, tolerance, {});
}

std::optional<HorizontalDistance> detail::horizontal_distance(const Outline &left, const Outline &right,
                                                              const Rational &tolerance, std::stop_token stop) {
    HorizontalSearch search(tolerance, std::move(stop));
    search.checkpoint();
    if (tolerance <= 0)
        throw std::invalid_argument("Horizontal distance tolerance must be positive");
    const auto left_count = count_segments(left), right_count = count_segments(right);
    if (!left_count || !right_count)
        return std::nullopt;
    return search.run(horizontal_arcs(left, left_count), horizontal_arcs(right, right_count));
}

} // namespace glyphometry
