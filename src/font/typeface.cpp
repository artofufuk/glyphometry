#include <glyphometry/typeface.hpp>
#include <glyphometry/font.hpp>
#include <glyphometry/truetype_plan.hpp>

#include "sfnt_writer.hpp"
#include "../geometry/polynomial.hpp"
#include "comparison_limits.hpp"

#include <algorithm>
#include <array>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {
using detail::GridLetter;
using detail::Polynomial;

void checkpoint(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Typeface compilation cancelled");
}

void validate(const TypefaceOptions &o, std::span<const Letter> input) {
    if (input.empty() || input.size() > 4096)
        throw std::invalid_argument("Expected 1 to 4096 letters");
    if (o.units_per_em < 16 || o.units_per_em > 16384 || o.ascent <= 0 || o.ascent > 32767 ||
        o.descent > 0 || o.descent < -32768 || o.family.empty() || o.family.size() > 120 ||
        o.postscript_name.empty() || o.postscript_name.size() > 63)
        throw std::invalid_argument("Invalid family, PostScript name or vertical metrics");
    if (detail::bit_size(o.tolerance) > 128 || o.tolerance < 0 || o.tolerance > o.units_per_em)
        throw std::invalid_argument("Tolerance must be between zero and one em");
    std::size_t remaining = 32768;
    for (const auto &letter : input) {
        const auto cp = letter.scalar;
        if (cp < 32 || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) || cp == 0xffff ||
            letter.advance > 65535 || letter.outline.units_per_em != o.units_per_em ||
            letter.outline.frame != "glyph-origin-x-right-y-up")
            throw std::invalid_argument("Invalid scalar, advance, units or coordinate frame");
        for (const auto &c : letter.outline.contours) {
            if (c.empty() || c.size() > remaining)
                throw std::invalid_argument("Empty contour or too many source segments");
            remaining -= c.size();
            for (const auto &s : c) {
                if (s.size() < 2 || s.size() > 4)
                    throw std::invalid_argument("Expected a line, quadratic or cubic");
                for (const auto &p : s)
                    if (detail::bit_size(p.x) > 128 || detail::bit_size(p.y) > 128 ||
                        p.x < -32768 || p.x > 32767 || p.y < -32768 || p.y > 32767)
                        throw std::invalid_argument("Control outside coordinate budget");
            }
        }
    }
}

struct Curve {
    Polynomial x, y;
};

Curve coefficients(const Segment &segment) {
    std::vector<Rational> x, y;
    for (const auto &p : segment) {
        x.push_back(p.x);
        y.push_back(p.y);
    }
    return {detail::from_bezier(x), detail::from_bezier(y)};
}

// Integral of |p| bounded by positivity of the Bernstein basis. On
// one-sign coefficient sets the integral is exact. Split mixed sets
// twice to reduce cancellation loss at direction changes.
Rational absolute_integral(const Polynomial &p, unsigned splits) {
    const auto b = detail::bernstein(p);
    Rational positive{}, negative{};
    for (const auto &v : b) {
        if (v > 0)
            positive += v;
        else
            negative -= v;
    }
    if (splits == 0 || positive == 0 || negative == 0)
        return (positive + negative) / b.size();
    const Rational half(1, 2);
    return (absolute_integral(detail::restrict_polynomial(p, 0, half), splits - 1) +
            absolute_integral(detail::restrict_polynomial(p, half, 1), splits - 1)) / 2;
}

// During linear motion from p to q the Jacobian is affine in time.
// A point whose winding changes must be covered by this sweep. Bound
// its area by integrating the absolute endpoint Jacobians in t and
// averaging in time. Shared endpoints make the moving contour closed.
Polynomial residual(const Segment &source, const Segment &encoded, Rational &swept) {
    const auto p = coefficients(source), q = coefficients(encoded);
    const auto dx = detail::subtract(q.x, p.x), dy = detail::subtract(q.y, p.y);
    if (detail::is_zero(dx) && detail::is_zero(dy))
        return {0};
    const auto jacobian = [&](const Curve &c) {
        return detail::subtract(detail::multiply(detail::derivative(c.x), dy),
                                detail::multiply(detail::derivative(c.y), dx));
    };
    swept += (absolute_integral(jacobian(p), 2) + absolute_integral(jacobian(q), 2)) / 2;
    if (detail::bit_size(swept) > 8192)
        throw std::length_error("Swept area exceeds arithmetic budget");
    return detail::add(detail::multiply(dx, dx), detail::multiply(dy, dy));
}

// The maximum occurs at an endpoint or a zero of the derivative. The
// two signed queries distinguish strictly positive excess from a tie.
bool within(const Polynomial &error, const Rational &limit) {
    const auto excess = detail::subtract(error, {limit});
    if (detail::evaluate(excess, 0) > 0 || detail::evaluate(excess, 1) > 0)
        return false;
    if (excess.size() <= 2)
        return true;
    const auto stationary = detail::derivative(excess);
    const auto q = detail::multiply(detail::derivative(stationary), excess);
    return detail::cauchy_index(q, stationary) +
           detail::cauchy_index(detail::multiply(q, excess), stationary) == 0;
}

struct Interval {
    Rational lo, hi, bound;
};

void measure(TransferError &report, const Polynomial &error, const QuadraticRange &range,
             std::size_t piece, const Rational &limit) {
    if (detail::is_zero(error))
        return;
    Rational integral{};
    for (std::size_t k = 0; k < error.size(); ++k)
        integral += error[k] / (k + 1);
    report.mean2 += integral / range.count;
    if (detail::bit_size(report.mean2) > 8192)
        throw std::length_error("Transfer integral exceeds arithmetic budget");

    const auto sample = [&](const Rational &t) {
        const auto value = detail::evaluate(error, t);
        if (value > report.lower2) {
            report.lower2 = value;
            report.contour = range.contour;
            report.segment = range.segment;
            report.parameter = (piece + t) / range.count;
        }
    };
    // Bisect only the interval that could still dominate the global
    // maximum. Even at the work cap every live bound remains valid.
    std::vector<Interval> live;
    const auto add = [&](const Rational &lo, const Rational &hi) {
        const auto coeff = detail::bernstein(detail::restrict_polynomial(error, lo, hi));
        live.push_back({lo, hi, *std::max_element(coeff.begin(), coeff.end())});
    };
    sample(0);
    sample(1);
    add(0, 1);
    for (unsigned step = 0;; ++step) {
        const auto worst = std::max_element(live.begin(), live.end(),
            [](const auto &a, const auto &b) { return a.bound < b.bound; });
        if (step == 12 || worst->bound <= report.lower2 + Rational(1, 65536)) {
            if (worst->bound > limit && !within(error, limit))
                throw std::runtime_error("Decoded curve exceeds the requested distance");
            report.upper2 = std::max(report.upper2, std::min(limit, worst->bound));
            return;
        }
        const auto interval = *worst;
        live.erase(worst);
        const Rational mid = (interval.lo + interval.hi) / 2;
        sample(mid);
        add(interval.lo, mid);
        add(mid, interval.hi);
    }
}

struct Prepared {
    GridLetter grid;
    std::vector<QuadraticRange> ranges;
    std::size_t stored{}, implied{};
};

Prepared prepare(const Letter &letter, const Rational &tolerance, std::size_t remaining, std::stop_token stop) {
    Prepared out{{letter.scalar, letter.advance, {}}, {}, 0, 0};
    if (letter.outline.contours.empty())
        return out;
    const std::span<const Outline> source(&letter.outline, 1);
    ComparisonLimits limits;
    limits.max_certificate_pieces = std::min<std::size_t>(32767, remaining);
    Rational budget = tolerance == 0 ? Rational(1) : tolerance;
    for (unsigned pass = 0; pass < 6; ++pass) {
        checkpoint(stop);
        auto quadratic = quadratic_plan(source, budget, limits, stop);
        checkpoint(stop);
        if (!quadratic.plan)
            throw std::invalid_argument("Invalid outline or quadratic partition budget exceeded");
        auto plan = truetype_plan(source, *quadratic.plan, tolerance, limits, stop);
        checkpoint(stop);
        if (plan.plan) {
            out.stored = plan.plan->stored_points;
            out.implied = plan.plan->implied_points;
            if (out.stored > remaining || out.stored > 32767)
                throw std::length_error("Too many stored TrueType points");
            out.grid.contours = std::move(plan.plan->masters.front());
            out.ranges = std::move(quadratic.plan->ranges);
            return out;
        }
        if (!plan.infeasible_contour || tolerance == 0)
            break;
        budget /= 2;
    }
    throw std::invalid_argument("Could not fit the integer grid within tolerance and partition limits");
}

LetterReport replay(const Letter &source, const Outline &decoded, const Prepared &plan,
                    const Rational &limit, std::stop_token stop) {
    LetterReport r{};
    r.scalar = source.scalar;
    r.advance = source.advance;
    r.segments = plan.ranges.size();
    r.stored = plan.stored;
    r.implied = plan.implied;
    if (decoded.contours.size() != source.outline.contours.size())
        throw std::runtime_error("Decoded contour count changed");
    for (std::size_t c = 0; c < decoded.contours.size(); ++c) {
        const auto a = signed_area(source.outline.contours[c]), b = signed_area(decoded.contours[c]);
        if (!a || !b || (a > 0) != (b > 0))
            throw std::invalid_argument("Zero signed area or changed contour orientation");
        r.source_area += a;
        r.output_area += b;
        if (detail::bit_size(r.source_area) > 8192)
            throw std::length_error("Area exceeds arithmetic budget");
    }
    for (const auto &range : plan.ranges) {
        const auto &path = decoded.contours.at(range.contour);
        const auto &input = source.outline.contours.at(range.contour).at(range.segment);
        if (range.first > path.size() || range.count > path.size() - range.first)
            throw std::invalid_argument("One or more segments collapsed on the grid");
        for (std::size_t k = 0; k < range.count; ++k) {
            checkpoint(stop);
            const auto &output = path[range.first + k];
            const auto original = range.count == 1 ? input :
                subsegment(input, Rational(k, range.count), Rational(k + 1, range.count));
            measure(r.error, residual(original, output, r.fill_change_upper), range, k, limit);
            ++r.pieces;
        }
        if (range.segment + 1 == source.outline.contours[range.contour].size() &&
            range.first + range.count != path.size())
            throw std::runtime_error("Decoded partition changed");
    }
    if (abs(r.output_area - r.source_area) > r.fill_change_upper)
        throw std::logic_error("Signed area change exceeds the swept area bound");
    if (r.segments)
        r.error.mean2 /= r.segments;
    return r;
}

Typeface compile(const TypefaceOptions &o, std::span<const Letter> letters,
                 std::span<const KerningPair> pairs, std::stop_token stop) {
    checkpoint(stop);
    validate(o, letters);
    std::vector<const Letter *> ordered;
    for (const auto &item : letters)
        ordered.push_back(&item);
    std::sort(ordered.begin(), ordered.end(), [](auto a, auto b) { return a->scalar < b->scalar; });

    std::vector<Prepared> prepared;
    std::vector<GridLetter> grid;
    std::size_t left = 262144;
    for (const auto *item : ordered) {
        if (!grid.empty() && grid.back().scalar == item->scalar)
            throw std::invalid_argument("Duplicate Unicode scalar");
        auto &plan = prepared.emplace_back(prepare(*item, o.tolerance, left, stop));
        left -= plan.stored;
        grid.push_back(std::move(plan.grid));
    }
    checkpoint(stop);
    Typeface result;
    result.bytes = detail::write_truetype(o.family, o.postscript_name, o.units_per_em, o.ascent, o.descent, grid, pairs);
    const Font font(result.bytes);
    if (font.units_per_em() != o.units_per_em || font.glyph_count() != grid.size() + 1)
        throw std::runtime_error("Decoded font metrics changed");
    result.sha256 = font.sha256();
    const Rational limit = o.tolerance * o.tolerance;
    for (std::size_t i = 0; i < grid.size(); ++i) {
        checkpoint(stop);
        const auto gid = static_cast<GlyphId>(i + 1);
        if (font.glyph_id(grid[i].scalar) != gid || font.default_advance(gid) != grid[i].advance)
            throw std::runtime_error("Decoded Unicode mapping or advance changed");
        result.letters.push_back(replay(*ordered[i], font.outline(gid), prepared[i], limit, stop));
    }
    checkpoint(stop);
    return result;
}
} // namespace

Typeface compile_typeface(const TypefaceOptions &o, std::span<const Letter> letters, std::stop_token stop) {
    return compile(o, letters, {}, stop);
}

Typeface compile_design(const FontDesign &design, std::stop_token stop) {
    return compile(design.options, design.letters, design.kerning, stop);
}
} // namespace glyphometry
