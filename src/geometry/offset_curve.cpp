#include <glyphometry/glyph_math.hpp>

#include "bezier_split.hpp"
#include "offset_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace glyphometry {

using namespace detail;

namespace {

void divide_by_t(Polynomial &p) {
    if (p.size() > 1)
        p.erase(p.begin());
}

void divide_by_one_minus_t(Polynomial &p) {
    if (p.size() <= 1)
        return;
    for (std::size_t i = 1; i + 1 < p.size(); ++i)
        p[i] += p[i - 1];
    p.pop_back();
    trim(p);
}

} // namespace

detail::Hodograph::Hodograph(const Segment &s)
    : x(derivative(from_bezier(coordinates(s, &Point::x)))), y(derivative(from_bezier(coordinates(s, &Point::y)))) {
    while (is_zero(at(0)) && (x.size() > 1 || y.size() > 1)) {
        divide_by_t(x);
        divide_by_t(y);
    }
    while (is_zero(at(1)) && (x.size() > 1 || y.size() > 1)) {
        divide_by_one_minus_t(x);
        divide_by_one_minus_t(y);
    }
}

std::vector<Rational> detail::offset_cuts(const Segment &s, bool turns) {
    struct Cut {
        Rational t;
        bool exact;
    };
    std::vector<Cut> all;
    const Rational tolerance(1, 1 << 20);
    const auto add = [&](const Rational &t, bool exact) {
        if (t > 0 && t < 1)
            all.push_back({t, exact});
    };
    const auto add_roots = [&](const auto &roots) {
        for (const auto &t : roots.exact)
            add(t, true);
        for (const auto &[lo, hi] : roots.enclosed)
            add((lo + hi) / 2, false);
    };

    const auto own = self_intersection(s, tolerance);
    if (own.kind == SelfIntersection::Kind::cusp)
        add((own.s[0] + own.s[1]) / 2, own.exact);
    if (turns) {
        if (s.size() == 4)
            add_roots(inflections(s, tolerance));
        add_roots(extrema(s, tolerance));
    }
    // Both derivatives also vanish at stationary points that are not cusps.
    const auto common = gcd(derivative(from_bezier(coordinates(s, &Point::x))),
                            derivative(from_bezier(coordinates(s, &Point::y))));
    if (common.size() > 1)
        add_roots(roots01(common, tolerance));

    std::sort(all.begin(), all.end(),
              [](const Cut &a, const Cut &b) { return a.t < b.t || (a.t == b.t && a.exact && !b.exact); });
    // One cut per place, exact if possible.
    const Rational separation(1, 1'000'000'000'000);
    std::vector<Cut> kept;
    for (const auto &cut : all) {
        if (cut.t <= separation || 1 - cut.t <= separation)
            continue;
        if (kept.empty() || cut.t - kept.back().t > separation)
            kept.push_back(cut);
        else if (cut.exact && !kept.back().exact)
            kept.back() = cut;
    }
    std::vector<Rational> result;
    result.reserve(kept.size());
    for (const auto &cut : kept)
        result.push_back(cut.t);
    return result;
}

namespace {

struct Vec {
    double x, y;
};

// Position and derivative of a segment in floating point.
std::pair<Vec, Vec> estimate(const Segment &s, double t) {
    const std::size_t degree = s.size() - 1;
    std::array<Vec, 4> p{}, v{};
    for (std::size_t i = 0; i <= degree; ++i)
        p[i] = {s[i].x.convert_to<double>(), s[i].y.convert_to<double>()};
    for (std::size_t i = 0; i < degree; ++i)
        v[i] = {static_cast<double>(degree) * (p[i + 1].x - p[i].x),
                static_cast<double>(degree) * (p[i + 1].y - p[i].y)};
    const auto reduce = [&](std::array<Vec, 4> &row, std::size_t n) {
        for (; n > 0; --n)
            for (std::size_t i = 0; i < n; ++i)
                row[i] = {(1 - t) * row[i].x + t * row[i + 1].x, (1 - t) * row[i].y + t * row[i + 1].y};
        return row[0];
    };
    return {reduce(p, degree), reduce(v, degree - 1)};
}

// Whether a candidate is far from the true offset at a few points. This saves
// the exact proof for most bad candidates and never accepts one.
bool clearly_off(const Segment &base, const Segment &candidate, const Rational &distance, const Rational &tolerance) {
    const double d = distance.convert_to<double>();
    const double limit = std::min(tolerance.convert_to<double>(), std::abs(d) / 2);
    const double limit2 = limit * limit * 1.05;
    if (!std::isfinite(d) || !std::isfinite(limit2))
        return false;
    for (const double t : {0.125, 0.25, 0.5, 0.75, 0.875}) {
        const auto [p, v] = estimate(base, t);
        const auto q = estimate(candidate, t).first;
        const double speed = std::hypot(v.x, v.y);
        if (!(speed > 0) || !std::isfinite(speed))
            continue;
        const double x = q.x - (p.x - d * v.y / speed), y = q.y - (p.y + d * v.x / speed);
        if (x * x + y * y > limit2)
            return true;
    }
    return false;
}

// Proves that at every parameter the candidate Q is within the tolerance e of
// B + d N / |N|, with N the left normal of B. With D = Q - B that is
// |D|^2 + d^2 - e^2 < 2 d (D . N) / |N|, and squaring removes the root once
// the right side is positive.
bool certify(const Segment &base, const Segment &candidate, const Rational &distance, const Rational &tolerance) {
    if (distance == 0)
        return candidate == base;
    if (clearly_off(base, candidate, distance, tolerance))
        return false;
    const Rational e = std::min<Rational>(tolerance, absolute(distance) / 2);
    const Hodograph h(base);
    const auto speed2 = add(multiply(h.x, h.x), multiply(h.y, h.y));
    if (is_zero(speed2) || !positive_on_01(speed2))
        return false;
    const auto difference = [&](Rational Point::*axis) {
        return subtract(from_bezier(coordinates(candidate, axis)), from_bezier(coordinates(base, axis)));
    };
    const auto dx = difference(&Point::x), dy = difference(&Point::y);
    const auto right = multiply({2 * distance}, subtract(multiply(dy, h.x), multiply(dx, h.y)));
    if (!positive_on_01(right))
        return false;
    const auto left = add(add(multiply(dx, dx), multiply(dy, dy)), {distance * distance - e * e});
    const auto margin = subtract(multiply(right, right), multiply(multiply(left, left), speed2));
    return evaluate(margin, Rational(1, 4)) > 0 && evaluate(margin, Rational(3, 4)) > 0 && positive_on_01(margin);
}

// Fits one curve to the offset of a piece without interior cuts. Every fit
// has the rounded offsets of both ends; they differ in the inner controls.
class OffsetFit {
  public:
    OffsetFit(const Segment &piece, const Rational &distance, const Rational &tolerance, const OffsetGrid &grid)
        : piece_(piece), distance_(distance), tolerance_(tolerance), grid_(grid), hodograph_(piece),
          start_tangent_(hodograph_.at(0)), end_tangent_(hodograph_.at(1)) {}

    std::optional<Segment> best() {
        if (is_zero(start_tangent_) || is_zero(end_tangent_))
            return std::nullopt;
        start_ = grid_.offset(piece_.front(), start_tangent_, distance_);
        end_ = grid_.offset(piece_.back(), end_tangent_, distance_);
        if (piece_.size() == 2)
            return certified(Segment{start_, end_});
        middle_tangent_ = hodograph_.at(Rational(1, 2));
        if (is_zero(middle_tangent_))
            return std::nullopt;
        for (const auto fit : {&OffsetFit::translated, &OffsetFit::through_middle, &OffsetFit::by_curvature,
                               &OffsetFit::offset_polygon})
            if (auto curve = certified((this->*fit)()))
                return curve;
        return std::nullopt;
    }

  private:
    const Segment &piece_;
    const Rational &distance_, &tolerance_;
    const OffsetGrid &grid_;
    Hodograph hodograph_;
    Point start_tangent_, middle_tangent_, end_tangent_;
    Point start_, end_;

    std::optional<Segment> certified(std::optional<Segment> curve) const {
        if (curve && !certify(piece_, *curve, distance_, tolerance_))
            curve.reset();
        return curve;
    }

    Point offset_estimate(const Point &p, const Point &tangent) const {
        return plus(p, scaled(left_normal(tangent), distance_ * inverse_sqrt(norm2(tangent))));
    }

    // The cubic that leaves and arrives along two given vectors.
    Segment cubic(const Point &leaving, const Point &arriving) const {
        return {start_, grid_.round(plus(start_, leaving)), grid_.round(minus(end_, arriving)), end_};
    }

    // Controls on one line only move sideways.
    std::optional<Segment> translated() const {
        if (cross(start_tangent_, end_tangent_) != 0 || dot(start_tangent_, end_tangent_) <= 0 ||
            !std::all_of(piece_.begin() + 1, piece_.end(), [&](const Point &p) {
                return cross(start_tangent_, minus(p, piece_.front())) == 0;
            }))
            return std::nullopt;
        const Point shift = minus(offset_estimate(piece_.front(), start_tangent_), piece_.front());
        Segment curve{start_};
        for (std::size_t i = 1; i + 1 < piece_.size(); ++i)
            curve.push_back(grid_.round(plus(piece_[i], shift)));
        curve.push_back(end_);
        return curve;
    }

    // Keeps the end tangents and meets the offset of the middle point: the
    // handles a T0 and b T1 satisfy a T0 - b T1 = 8/3 (middle - chord middle).
    std::optional<Segment> through_middle() const {
        const Rational det = cross(start_tangent_, end_tangent_);
        if (det == 0)
            return std::nullopt;
        const Point middle = offset_estimate(evaluate(piece_, Rational(1, 2)), middle_tangent_);
        const Point pull = scaled(minus(middle, midpoint(start_, end_)), Rational(8, 3));
        const Rational a = cross(pull, end_tangent_) / det, b = cross(pull, start_tangent_) / det;
        if (a <= 0 || b <= 0)
            return std::nullopt;
        return cubic(scaled(start_tangent_, a), scaled(end_tangent_, b));
    }

    // The speed of an offset is that of the curve times 1 - d k.
    std::optional<Segment> by_curvature() const {
        const Point v0 = tangent(piece_, 0), v1 = tangent(piece_, 1);
        if (is_zero(v0) || is_zero(v1))
            return std::nullopt;
        const auto third_of_speed = [&](int t) -> Rational {
            const auto k = curvature(piece_, t);
            return (1 - distance_ * k.cross * inverse_sqrt(k.speed2) / k.speed2) / 3;
        };
        const Rational a = third_of_speed(0), b = third_of_speed(1);
        if (a <= 0 || b <= 0)
            return std::nullopt;
        return cubic(scaled(v0, a), scaled(v1, b));
    }

    // Offsets the sides of the control polygon and intersects them.
    std::optional<Segment> offset_polygon() const {
        if (piece_.size() == 3) {
            const Rational det = cross(start_tangent_, end_tangent_);
            if (det == 0)
                return std::nullopt;
            const Rational a = cross(minus(end_, start_), end_tangent_) / det;
            return Segment{start_, grid_.round(plus(start_, scaled(start_tangent_, a))), end_};
        }
        const Point side = minus(piece_[2], piece_[1]);
        const Rational det0 = cross(start_tangent_, side), det1 = cross(side, end_tangent_);
        if (is_zero(side) || det0 == 0 || det1 == 0)
            return std::nullopt;
        const Point on_side = offset_estimate(piece_[1], side);
        const Rational a = cross(minus(on_side, start_), side) / det0;
        const Rational b = cross(minus(end_, on_side), side) / det1;
        return cubic(scaled(start_tangent_, a), scaled(end_tangent_, b));
    }
};

bool append_offset(const Segment &piece, const Rational &distance, const Rational &tolerance, const OffsetGrid &grid,
                   unsigned splits, std::vector<Segment> &out) {
    if (auto curve = OffsetFit(piece, distance, tolerance, grid).best()) {
        out.push_back(std::move(*curve));
        return true;
    }
    if (splits == 0)
        return false;
    const auto [left, right] = halves(piece);
    return append_offset(left, distance, tolerance, grid, splits - 1, out) &&
           append_offset(right, distance, tolerance, grid, splits - 1, out);
}

} // namespace

std::optional<std::vector<Segment>> offset_curve(const Segment &segment, const Rational &distance,
                                                 const Rational &tolerance, unsigned max_depth) {
    require_segment(segment);
    if (tolerance <= 0)
        throw std::invalid_argument("Offset tolerance must be positive");
    if (distance == 0)
        return std::vector<Segment>{segment};
    if (is_zero(start_direction(segment)))
        return std::nullopt;
    const OffsetGrid grid(tolerance, distance);
    std::vector<Segment> out;
    const auto cuts = segment.size() == 2 ? std::vector<Rational>{} : offset_cuts(segment, true);
    for (const auto &piece : split_at(segment, cuts))
        if (!append_offset(piece, distance, tolerance, grid, max_depth, out))
            return std::nullopt;
    return out;
}

} // namespace glyphometry
