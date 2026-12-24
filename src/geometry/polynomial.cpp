#include "polynomial.hpp"

#include <algorithm>
#include <stdexcept>

namespace glyphometry::detail {
namespace {

using boost::multiprecision::cpp_int;

int sign(const Rational &v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

Rational binomial(unsigned n, unsigned k) {
    Rational r = 1;
    for (unsigned i = 1; i <= k; ++i)
        r = r * (n - k + i) / i;
    return r;
}

} // namespace

std::pair<Polynomial, Polynomial> divide_polynomials(Polynomial a, const Polynomial &b) {
    if (b.empty() || b.back() == 0)
        throw std::invalid_argument("Expected a nonzero polynomial with nonzero leading term");
    trim(a);
    Polynomial q(a.size() >= b.size() ? a.size() - b.size() + 1 : 1, 0);
    while (a.size() >= b.size() && !(a.size() == 1 && a[0] == 0)) {
        const std::size_t shift = a.size() - b.size();
        const Rational f = a.back() / b.back();
        q[shift] = f;
        for (std::size_t i = 0; i < b.size(); ++i)
            a[shift + i] -= f * b[i];
        a.pop_back();
        trim(a);
        if (a.size() < b.size())
            break;
    }
    trim(q);
    return {q, a};
}

namespace {

unsigned variations(const std::vector<Rational> &b) {
    unsigned v = 0;
    int last = 0;
    for (const auto &c : b) {
        const int s = sign(c);
        if (s == 0)
            continue;
        if (last && s != last)
            ++v;
        last = s;
    }
    return v;
}

} // namespace

Polynomial restrict_polynomial(const Polynomial &p, const Rational &lo, const Rational &hi) {
    // Coefficients of p(lo + (hi - lo) s) in s, by Horner in polynomials.
    if (p.empty())
        return {0};
    Polynomial q{p.back()};
    for (std::size_t k = p.size() - 1; k-- > 0;) {
        Polynomial next(q.size() + 1, 0);
        for (std::size_t i = 0; i < q.size(); ++i) {
            next[i] += q[i] * lo;
            next[i + 1] += q[i] * (hi - lo);
        }
        next[0] += p[k];
        q = std::move(next);
    }
    return q;
}

namespace {
struct Enclosure {
    Rational lo, hi;
    Polynomial p; // square free, one root in (lo,hi), nonzero at lo and hi
};

// Descartes' rule in the Bernstein basis: the number of roots in (lo,hi) is
// at most the sign variations of the coefficients and has the same parity.
struct Isolator {
    std::vector<Enclosure> &out;
    std::vector<Rational> &exact;

    void run(const Polynomial &p, const Rational &lo, const Rational &hi, unsigned depth) {
        const auto b = bernstein(restrict_polynomial(p, lo, hi));
        const unsigned v = variations(b);
        if (v == 0)
            return;
        if (v == 1) {
            out.push_back({lo, hi, p});
            return;
        }
        if (depth > 4096)
            throw std::runtime_error("Root isolation did not separate the roots");
        const Rational mid = (lo + hi) / 2;
        if (evaluate(p, mid) == 0) {
            // Divide out the exact root so that no interval ends on a root.
            exact.push_back(mid);
            const auto h = divide_polynomials(p, Polynomial{-mid, 1}).first;
            run(h, lo, mid, depth + 1);
            run(h, mid, hi, depth + 1);
            return;
        }
        run(p, lo, mid, depth + 1);
        run(p, mid, hi, depth + 1);
    }
};

} // namespace

void trim(Polynomial &p) {
    while (p.size() > 1 && p.back() == 0)
        p.pop_back();
    if (p.empty())
        p.push_back(0);
}

namespace {

// Use one-sided signs to exclude poles exactly at either endpoint.
int inward_sign(Polynomial p, int endpoint) {
    int factor = 1;
    while (!is_zero(p)) {
        if (const int s = sign(evaluate(p, endpoint)))
            return factor * s;
        p = derivative(p);
        if (endpoint == 1)
            factor = -factor;
    }
    return 0;
}

} // namespace

int cauchy_index(Polynomial numerator, Polynomial denominator) {
    trim(denominator);
    trim(numerator);
    if (is_zero(denominator))
        throw std::invalid_argument("Cauchy index needs a nonzero denominator");
    // Polynomial parts are continuous. The signed remainder sequence
    // loses one variation at an upward pole and gains one at a downward pole.
    if (numerator.size() >= denominator.size())
        numerator = divide_polynomials(std::move(numerator), denominator).second;
    int left = inward_sign(denominator, 0);
    int right = inward_sign(denominator, 1);
    int index = 0;
    while (!is_zero(numerator)) {
        const int a = inward_sign(numerator, 0);
        const int b = inward_sign(numerator, 1);
        index += (left != a) - (right != b);
        left = a;
        right = b;
        auto remainder = divide_polynomials(std::move(denominator), numerator).second;
        for (auto &r : remainder)
            r = -r;
        denominator = std::move(numerator);
        numerator = std::move(remainder);
    }
    return index;
}

Polynomial add(Polynomial a, const Polynomial &b) {
    a.resize(std::max(a.size(), b.size()), 0);
    for (std::size_t i = 0; i < b.size(); ++i)
        a[i] += b[i];
    trim(a);
    return a;
}

Polynomial subtract(Polynomial a, const Polynomial &b) {
    a.resize(std::max(a.size(), b.size()), 0);
    for (std::size_t i = 0; i < b.size(); ++i)
        a[i] -= b[i];
    trim(a);
    return a;
}

Polynomial multiply(const Polynomial &a, const Polynomial &b) {
    Polynomial c(a.size() + b.size() - 1, 0);
    for (std::size_t i = 0; i < a.size(); ++i)
        for (std::size_t j = 0; j < b.size(); ++j)
            c[i + j] += a[i] * b[j];
    trim(c);
    return c;
}

bool is_zero(const Polynomial &p) { return p.size() == 1 && p[0] == 0; }

Polynomial gcd(Polynomial a, Polynomial b) {
    trim(a);
    trim(b);
    while (!is_zero(b)) {
        auto r = divide_polynomials(a, b).second;
        a = std::move(b);
        b = std::move(r);
    }
    return a;
}

Rational evaluate(const Polynomial &p, const Rational &t) {
    Rational v = 0;
    for (std::size_t i = p.size(); i-- > 0;)
        v = v * t + p[i];
    return v;
}

Polynomial derivative(const Polynomial &p) {
    Polynomial d;
    for (std::size_t i = 1; i < p.size(); ++i)
        d.push_back(p[i] * static_cast<int>(i));
    trim(d);
    return d;
}

Polynomial from_bezier(const std::vector<Rational> &c) {
    const unsigned n = static_cast<unsigned>(c.size() - 1);
    Polynomial p(n + 1, 0);
    for (unsigned k = 0; k <= n; ++k) {
        Rational sum = 0;
        for (unsigned i = 0; i <= k; ++i) {
            const Rational term = binomial(k, i) * c[i];
            if ((k - i) % 2)
                sum -= term;
            else
                sum += term;
        }
        p[k] = binomial(n, k) * sum;
    }
    trim(p);
    return p;
}

RootSet roots01(Polynomial p, const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Root tolerance must be positive");
    trim(p);
    RootSet r;
    if (p.size() == 1)
        return r;
    // The square free part has the same distinct roots, each simple.
    const auto g = gcd(p, derivative(p));
    Polynomial f = divide_polynomials(p, g).first;
    // Roots at the ends of [0,1] are exact; divide them out.
    for (const Rational &end : {Rational(0), Rational(1)})
        if (evaluate(f, end) == 0) {
            r.exact.push_back(end);
            f = divide_polynomials(f, Polynomial{-end, 1}).first;
        }
    if (f.size() == 2) {
        const Rational t = -f[0] / f[1];
        if (t > 0 && t < 1)
            r.exact.push_back(t);
    } else if (f.size() == 3) {
        // A rational square discriminant gives exact roots.
        const Rational disc = f[1] * f[1] - 4 * f[2] * f[0];
        if (disc >= 0) {
            const cpp_int a = numerator(disc), b = denominator(disc);
            const cpp_int sa = boost::multiprecision::sqrt(a), sb = boost::multiprecision::sqrt(b);
            if (sa * sa == a && sb * sb == b) {
                const Rational s(sa, sb);
                for (const Rational &t : std::array<Rational, 2>{(-f[1] - s) / (2 * f[2]), (-f[1] + s) / (2 * f[2])})
                    if (t > 0 && t < 1 && std::find(r.exact.begin(), r.exact.end(), t) == r.exact.end())
                        r.exact.push_back(t);
                std::sort(r.exact.begin(), r.exact.end());
                return r;
            }
        }
    }
    if (f.size() > 2) {
        std::vector<Enclosure> found;
        Isolator{found, r.exact}.run(f, 0, 1, 0);
        // Splitting at an exact root leaves it as an end of its neighbours.
        const auto known = r.exact;
        const auto is_root = [&](const Rational &t) {
            return std::find(known.begin(), known.end(), t) != known.end();
        };
        // Bisect each isolating interval down to the tolerance and off the known roots.
        for (auto &e : found) {
            const int sl = sign(evaluate(e.p, e.lo));
            bool hit = false;
            while (e.hi - e.lo > tolerance || is_root(e.lo) || is_root(e.hi)) {
                const Rational mid = (e.lo + e.hi) / 2;
                const int sm = sign(evaluate(e.p, mid));
                if (sm == 0) {
                    r.exact.push_back(mid);
                    hit = true;
                    break;
                }
                (sm == sl ? e.lo : e.hi) = mid;
            }
            if (!hit)
                r.enclosed.push_back({e.lo, e.hi});
        }
        std::sort(r.enclosed.begin(), r.enclosed.end());
    }
    std::sort(r.exact.begin(), r.exact.end());
    return r;
}

std::vector<Rational> bernstein(const Polynomial &p) {
    Polynomial q = p;
    trim(q);
    const unsigned n = static_cast<unsigned>(q.size() - 1);
    std::vector<Rational> b(n + 1);
    for (unsigned i = 0; i <= n; ++i)
        for (unsigned k = 0; k <= i; ++k)
            b[i] += binomial(i, k) / binomial(n, k) * q[k];
    return b;
}

namespace {
bool bernstein_pos(const std::vector<Rational> &b, unsigned depth) {
    if (b.front() <= 0 || b.back() <= 0)
        return false;
    if (std::all_of(b.begin(), b.end(), [](const Rational &c) { return c >= 0; }))
        return true;
    if (depth >= 7)
        return false;
    const std::size_t n = b.size() - 1;
    std::vector<Rational> row = b;
    std::vector<Rational> left(n + 1), right(n + 1);
    left[0] = row.front();
    right[n] = row.back();
    for (std::size_t k = 1; k <= n; ++k) {
        for (std::size_t j = 0; j <= n - k; ++j)
            row[j] = (row[j] + row[j + 1]) / 2;
        left[k] = row[0];
        right[n - k] = row[n - k];
    }
    if (left.back() <= 0)
        return false;
    return bernstein_pos(left, depth + 1) && bernstein_pos(right, depth + 1);
}
} // namespace

bool positive_on_01(Polynomial p) {
    trim(p);
    if (is_zero(p))
        return false;
    if (evaluate(p, 0) <= 0 || evaluate(p, 1) <= 0 || evaluate(p, Rational(1, 2)) <= 0)
        return false;
    if (p.size() == 1)
        return true;
    return bernstein_pos(bernstein(p), 0);
}

} // namespace glyphometry::detail
