#include "deviation_curve.hpp"

#include <array>
#include <iostream>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using namespace glyphometry;
using boost::multiprecision::cpp_int;
using Relation = DeviationRelation;

// Decide the sign of the maximum by counting roots of the quartic
// margin itself. The solver instead isolates stationary parameters.
// Keep the oracle's polynomial arithmetic independent of the solver.
using Poly = std::vector<Rational>; // Ascending powers, empty for zero.

void trim(Poly &p) {
    while (!p.empty() && p.back() == 0)
        p.pop_back();
}

Rational value(const Poly &p, const Rational &x) {
    Rational y = 0;
    for (auto it = p.rbegin(); it != p.rend(); ++it)
        y = y * x + *it;
    return y;
}

Poly derivative(const Poly &p) {
    Poly d;
    for (std::size_t i = 1; i < p.size(); ++i)
        d.push_back(p[i] * i);
    return d;
}

std::pair<Poly, Poly> divide(Poly a, const Poly &b) {
    if (b.empty())
        throw std::logic_error("Oracle division by zero");
    Poly q(a.size() < b.size() ? 0 : a.size() - b.size() + 1);
    while (a.size() >= b.size()) {
        const auto shift = a.size() - b.size();
        q[shift] = a.back() / b.back();
        for (std::size_t i = 0; i < b.size(); ++i)
            a[shift + i] -= q[shift] * b[i];
        trim(a);
    }
    return {std::move(q), std::move(a)};
}

Poly quotient(const Poly &p, const Poly &factor) {
    auto [q, remainder] = divide(p, factor);
    if (!remainder.empty())
        throw std::logic_error("Oracle factor does not divide polynomial");
    return q;
}

Poly monic_gcd(Poly a, Poly b) {
    while (!b.empty()) {
        auto remainder = divide(a, b).second;
        a = std::move(b);
        b = std::move(remainder);
    }
    const Rational leading = a.back();
    for (auto &coefficient : a)
        coefficient /= leading;
    return a;
}

// One-sided limits keep roots at lo and hi out of the Sturm count.
int side_sign(Poly p, const Rational &x, int direction) {
    int factor = 1;
    while (!p.empty()) {
        const auto y = value(p, x);
        if (y != 0)
            return y > 0 ? factor : -factor;
        p = derivative(p);
        factor *= direction;
    }
    throw std::logic_error("Zero polynomial in Sturm chain");
}

bool interior_root(const Poly &p, const Rational &lo, const Rational &hi) {
    if (p.size() < 2)
        return false;
    std::vector<Poly> chain{p, derivative(p)};
    for (;;) {
        auto next = divide(chain[chain.size() - 2], chain.back()).second;
        if (next.empty())
            break;
        for (auto &coefficient : next)
            coefficient = -coefficient;
        chain.push_back(std::move(next));
    }
    const auto variations = [&](const Rational &x, int direction) {
        int previous = 0, changes = 0;
        for (const auto &item : chain) {
            const int sign = side_sign(item, x, direction);
            changes += previous != 0 && previous != sign;
            previous = sign;
        }
        return changes;
    };
    const int count = variations(lo, 1) - variations(hi, -1);
    if (count < 0)
        throw std::logic_error("Negative Sturm count");
    return count > 0;
}

Relation maximum(Poly p, const Rational &level, const MeasureInterval &domain = {0, 1}) {
    p[0] -= level;
    trim(p);
    if (p.empty())
        return Relation::equal;
    const auto &[lo, hi] = domain;
    const auto left = value(p, lo), right = value(p, hi);
    if (left > 0 || right > 0)
        return Relation::above;
    if (lo == hi)
        return left == 0 ? Relation::equal : Relation::below;
    if (side_sign(p, lo, 1) > 0)
        return Relation::above;

    // We start negative. An odd-multiplicity interior root forces a
    // positive value. Even roots can only touch zero. Strip one copy
    // of each remaining factor per pass to recover the multiplicities.
    bool hit = left == 0 || right == 0;
    auto repeated = monic_gcd(p, derivative(p));
    auto distinct = quotient(p, repeated);
    for (unsigned order = 1; distinct.size() > 1; ++order) {
        if (order > 4)
            throw std::logic_error("Multiplicity exceeds degree");
        auto common = monic_gcd(distinct, repeated);
        if (interior_root(quotient(distinct, common), lo, hi)) {
            if (order % 2)
                return Relation::above;
            hit = true;
        }
        repeated = quotient(repeated, common);
        distinct = std::move(common);
    }
    return hit ? Relation::equal : Relation::below;
}

Poly squared_length(const Segment &curve) {
    Poly p(5);
    for (auto axis : {&Point::x, &Point::y}) {
        const auto &c = curve[0].*axis;
        const Rational b = 2 * (curve[1].*axis - c);
        const Rational a = curve[2].*axis - 2 * curve[1].*axis + c;
        p[0] += c * c;
        p[1] += 2 * b * c;
        p[2] += b * b + 2 * a * c;
        p[3] += 2 * a * b;
        p[4] += a * a;
    }
    return p;
}

void check(const Segment &q, const Rational &level, unsigned bits) {
    const ComparisonLimits limits;
    WorkStats stats;
    const detail::ComparisonBudget budget{limits, {}, stats};
    const auto result = detail::curve_deviation(q, level, bits, budget);
    const auto &peak = result.squared, &t = result.parameter;
    const auto p = squared_length(q);
    const auto expected = maximum(p, level);
    const auto require = [&](bool ok, const char *what) {
        if (ok)
            return;
        for (const auto &v : q)
            std::cerr << '(' << v.x << ',' << v.y << ") ";
        std::cerr << "level=" << level << " bits=" << bits << " peak=[" << peak.lower << ',' << peak.upper
                  << "] t=[" << t.lower << ',' << t.upper << "]\n";
        throw std::runtime_error(what);
    };
    require(result.relation == expected, "Wrong threshold relation");
    require(0 <= peak.lower && peak.lower <= peak.upper && peak.upper - peak.lower <= Rational(1, cpp_int(1) << bits),
            "Invalid peak enclosure width");
    require(maximum(p, peak.lower) != Relation::below && maximum(p, peak.upper) != Relation::above,
            "Peak enclosure excludes the maximum");
    require(0 <= t.lower && t.lower <= t.upper && t.upper <= 1, "Invalid parameter enclosure");
    require(maximum(p, peak.lower, t) != Relation::below, "Witness falls short of the lower bound");
    if (expected == Relation::above)
        require(maximum(p, level, t) == Relation::above, "Witness never exceeds the threshold");
}

void small_controls() {
    for (int code = 0; code < 729; ++code) { // Three choices for each of six coordinates.
        int digits = code;
        Segment q(3);
        for (auto &p : q) {
            p.x = digits % 3 - 1;
            digits /= 3;
            p.y = digits % 3 - 1;
            digits /= 3;
        }
        check(q, 0, 0);
        check(q, 1, 0);
        check(q, value(squared_length(q), Rational(1, 2)), 0);
    }
}

void rational_controls() {
    std::mt19937 rng(47262841);
    const auto scalar = [&]() -> Rational {
        const int n = static_cast<int>(rng() % 41) - 20;
        return {n, 1 + rng() % 9};
    };
    const Rational epsilon(1, cpp_int(1) << 100);
    constexpr std::array<unsigned, 4> bits{0, 3, 17, 64};
    for (unsigned i = 0; i < 1800; ++i) {
        const Segment q{{scalar(), scalar()}, {scalar(), scalar()}, {scalar(), scalar()}};
        Rational level;
        if (i % 3 == 0)
            level = value(squared_length(q), Rational(rng() % 10, 9));
        else if (i % 3 == 1)
            level = value(squared_length(q), Rational(i % 2)) + epsilon;
        else
            level = Rational(rng() % 350, 7);
        check(q, level, bits[i % bits.size()]);
    }
}

} // namespace

int main() {
    try {
        small_controls();
        rational_controls();
        std::cout << "3987 squared deviation checks passed\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
