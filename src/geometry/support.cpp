#include <glyphometry/support.hpp>
#include "comparison_limits.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {

using boost::multiprecision::cpp_int;
using detail::ComparisonBudget;

int sign(const Rational &x) { return (x > 0) - (x < 0); }

int root_sign(const SupportValue &value) {
    if (value.radicand < 0)
        throw std::invalid_argument("Expected a nonnegative radicand");
    return value.radicand == 0 ? 0 : (value.negative_root ? -1 : 1);
}

Rational checked(Rational value, const ComparisonBudget *budget) {
    if (budget)
        return budget->bounded(std::move(value));
    return value;
}

// Sign of a + s sqrt(q). Only square terms with opposing signs.
int radical_sign(const Rational &a, int s, const Rational &q, const ComparisonBudget *budget) {
    const int r = sign(a);
    if (!r)
        return s;
    if (!s || r == s)
        return r;
    const auto square = checked(a * a, budget);
    return r * ((square > q) - (square < q));
}

int compare_values(const SupportValue &x, const SupportValue &y, const ComparisonBudget *budget = nullptr) {
    const int s = root_sign(x), t = root_sign(y);
    if (!s && !t)
        return (x.offset > y.offset) - (x.offset < y.offset);

    // Compare L = a + s sqrt(p) with R = t sqrt(q). For like signs,
    // L^2 - R^2 has only one radical. The sign reverses for L,R < 0.
    const auto a = checked(x.offset - y.offset, budget);
    const int left = radical_sign(a, s, x.radicand, budget);
    if (left != t)
        return left > t ? 1 : -1;
    if (!left)
        return 0;
    const auto square = checked(a * a, budget);
    const auto base = checked(square + x.radicand - y.radicand, budget);
    const auto radicand = checked(4 * square * x.radicand, budget);
    return left * radical_sign(base, s * sign(a), radicand, budget);
}

void check_bits(unsigned bits) {
    if (bits > 64)
        throw std::invalid_argument("At most 64 fractional bits for support bounds");
}

// Integer sqrt gives floor(2^bits sqrt(n*d)). Divide by d for the
// dyadic cell of the radical. Adding the offset can cross one grid line.
MeasureInterval enclose(const SupportValue &x, unsigned bits) {
    const int s = root_sign(x);
    if (!s)
        return {x.offset, x.offset};
    const cpp_int n = numerator(x.radicand), d = denominator(x.radicand);
    const cpp_int scale = cpp_int(1) << bits;
    const cpp_int product = (n * d) << (2 * bits);
    const cpp_int root = boost::multiprecision::sqrt(product);
    if (root * root == product) {
        const Rational exact = x.offset + s * Rational(root, d * scale);
        return {exact, exact};
    }

    const Rational shifted = x.offset * scale;
    const cpp_int p = numerator(shifted), q = denominator(shifted);
    cpp_int index = p / q;
    if (p < 0 && q != 1)
        --index; // Integer division rounds toward zero.
    index += s * (root / d);
    if (s < 0)
        --index;
    if (x.compare(Rational(index + 1, scale)) > 0)
        ++index;
    return {Rational(index, scale), Rational(index + 1, scale)};
}

struct Candidates {
    const ComparisonBudget &budget;
    DirectionalSupport range;
    bool min_overflow = false, max_overflow = false;

    void consider(SupportExtreme &side, bool &overflow, int order, const SupportValue &value,
                  const SupportHit &hit) {
        const int relation = side.locations.empty() ? order : compare_values(value, side.value, &budget);
        if (relation == -order)
            return;
        if (relation == order) {
            side.value = value;
            side.locations.clear();
            overflow = false;
        }
        // A later strict improvement may discard this entire tie set.
        if (side.locations.size() == budget.limits.max_certificate_pieces)
            overflow = true;
        else
            side.locations.push_back(hit);
    }

    void offer(const SupportValue &value, const SupportHit &hit) {
        budget.visit();
        consider(range.minimum, min_overflow, -1, value, hit);
        consider(range.maximum, max_overflow, 1, value, hit);
    }

    void finish() const {
        const auto low = range.minimum.locations.size(), high = range.maximum.locations.size();
        if (min_overflow || max_overflow || low > budget.limits.max_certificate_pieces - high)
            throw StopReason::certificate_limit;
        budget.stats.certificate_pieces = low + high;
    }
};

// Use the power form a t^3 + b t^2 + c t + d for the projected segment.
void stationary_points(const std::array<Rational, 4> &p, bool cubic, SupportHit hit, Candidates &out) {
    const auto &budget = out.budget;
    const Rational &d = p[0];
    const Rational c = budget.bounded((cubic ? 3 : 2) * (p[1] - d));
    const Rational b = budget.bounded((cubic ? 3 : 1) * (p[2] - 2 * p[1] + d));
    const Rational a = cubic ? budget.bounded(p[3] - 3 * p[2] + 3 * p[1] - d) : Rational(0);
    if (!a) {
        if (b != 0) {
            const Rational t = budget.bounded(-c / (2 * b));
            if (t > 0 && t < 1) {
                hit.parameter = {t};
                out.offer({budget.bounded(d + t * c / 2)}, hit);
            }
        }
        return;
    }

    const Rational disc = budget.bounded(b * b - 3 * a * c);
    if (disc <= 0)
        return; // A double derivative root does not reverse direction.

    // At t = -b/(3a) +/- sqrt(q), q = disc/(9a^2), the value is
    // f(-b/(3a)) -/+ 2a q sqrt(q). Visit the smaller parameter first.
    const Rational center = budget.bounded(-b / (3 * a));
    const Rational q = budget.bounded(disc / (9 * a * a));
    const Rational mid = budget.bounded(d + center * (c + 2 * b * center / 3));
    const Rational radius2 = budget.bounded(4 * a * a * q * q * q);
    for (bool smaller : {true, false}) {
        hit.parameter = {center, q, smaller};
        if (compare_values(hit.parameter, {}, &budget) > 0 && compare_values(hit.parameter, {1}, &budget) < 0)
            out.offer({mid, radius2, smaller == (a < 0)}, hit);
    }
}

void project(const Segment &segment, const Point &direction, SupportHit hit, Candidates &out) {
    std::array<Rational, 4> p{};
    for (std::size_t i = 0; i < segment.size(); ++i)
        p[i] = out.budget.bounded(direction.x * segment[i].x + direction.y * segment[i].y);
    const auto &last = p[segment.size() - 1];
    const auto [lo, hi] = std::minmax(p[0], last);
    // All Bernstein weights are positive at interior parameters. If
    // the endpoint span contains every control, an interior tie is
    // possible only when every control has the same projection.
    const bool contained = std::all_of(p.begin() + 1, p.begin() + segment.size() - 1,
                                       [&](const Rational &v) { return lo <= v && v <= hi; });
    hit.whole_segment = contained && lo == hi;
    out.offer({p[0]}, hit);
    if (!contained)
        stationary_points(p, segment.size() == 4, hit, out);
}

} // namespace

int SupportValue::compare(const Rational &level) const {
    return radical_sign(offset - level, root_sign(*this), radicand, nullptr);
}

int SupportValue::compare(const SupportValue &other) const {
    return compare_values(*this, other);
}

MeasureInterval SupportValue::bounds(unsigned bits) const {
    check_bits(bits);
    return enclose(*this, bits);
}

int DirectionalSupport::compare_width(const Rational &level) const {
    auto shifted = minimum.value;
    shifted.offset += level;
    return maximum.value.compare(shifted);
}

MeasureInterval DirectionalSupport::width(unsigned bits) const {
    check_bits(bits);
    const auto a = enclose(minimum.value, bits + 1), b = enclose(maximum.value, bits + 1);
    return {std::max(Rational(0), Rational(b.lower - a.upper)), b.upper - a.lower};
}

SupportResult directional_support(const Outline &outline, const Point &direction, const ComparisonLimits &limits,
                                  std::stop_token stop) {
    if (direction == Point{})
        throw std::invalid_argument("Expected a nonzero support direction");
    SupportResult result;
    const ComparisonBudget budget{limits, stop, result.stats};
    try {
        budget.visit();
        result.stats.max_input_bits = std::max(detail::bit_size(direction.x), detail::bit_size(direction.y));
        if (result.stats.max_input_bits > limits.max_coordinate_bits)
            throw StopReason::coordinate_bits;
        result.stats.left_segments = budget.validate_input(outline);
        if (outline.contours.empty())
            return result;
        Candidates candidates{budget, {}};
        for (std::size_t i = 0; i < outline.contours.size(); ++i)
            for (std::size_t j = 0; j < outline.contours[i].size(); ++j)
                project(outline.contours[i][j], direction, {i, j, {}}, candidates);
        budget.visit();
        candidates.finish();
        result.range = std::move(candidates.range);
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}

} // namespace glyphometry
