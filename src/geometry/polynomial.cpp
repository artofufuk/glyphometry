#include "polynomial.hpp"
#include "rational_math.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>

namespace glyphometry::detail {
namespace {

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

int sign_beside(Polynomial p, const Rational &t, bool after) {
    for (int order = 0; !is_zero(p); ++order) {
        const int s = sign(evaluate(p, t));
        if (s != 0)
            return after || order % 2 == 0 ? s : -s;
        p = derivative(p);
    }
    return 0;
}

namespace {

using Integer = boost::multiprecision::cpp_int;

// A polynomial times a positive number, which keeps its roots and signs.
using IntegerPolynomial = std::vector<Integer>;

IntegerPolynomial to_integers(const Polynomial &values) {
    Integer common = 1;
    for (const auto &v : values)
        common = lcm(common, denominator(v));
    IntegerPolynomial out;
    out.reserve(values.size());
    for (const auto &v : values)
        out.push_back(numerator(v) * (common / denominator(v)));
    return out;
}

// The interval from k / 2^m to (k + 1) / 2^m. Bisection of [0,1] visits no
// others, so signs can be found without reducing a single fraction.
struct Dyadic {
    Integer k = 0;
    unsigned m = 0;

    Rational lower() const { return {k, Integer(1) << m}; }
    Rational upper() const { return {k + 1, Integer(1) << m}; }
    Rational middle() const { return {2 * k + 1, Integer(1) << (m + 1)}; }
    Dyadic left() const { return {2 * k, m + 1}; }
    Dyadic right() const { return {2 * k + 1, m + 1}; }
};

// Whether a polynomial has no root in common with its derivative, tried modulo
// a prime. A common factor would remain one there, so true is certain. False
// can be an accident of the prime.
bool square_free_modulo_prime(const IntegerPolynomial &p) {
    constexpr std::uint64_t prime = 2147483647;
    using Residues = std::vector<std::uint64_t>;
    const auto inverse = [](std::uint64_t v) {
        std::uint64_t out = 1;
        for (auto e = prime - 2; e != 0; e >>= 1, v = v * v % prime)
            if (e & 1)
                out = out * v % prime;
        return out;
    };
    Residues a, b;
    for (const auto &c : p) {
        const Integer r = c % prime;
        a.push_back((r < 0 ? Integer(r + prime) : r).convert_to<std::uint64_t>());
    }
    if (a.back() == 0)
        return false;
    for (std::size_t i = 1; i < a.size(); ++i)
        b.push_back(a[i] * (i % prime) % prime);
    while (b.size() > 1) {
        const auto scale = inverse(b.back());
        while (a.size() >= b.size()) {
            const auto factor = a.back() * scale % prime;
            for (std::size_t i = 0; i < b.size(); ++i) {
                auto &c = a[a.size() - b.size() + i];
                c = (c + (prime - factor) * b[i]) % prime;
            }
            a.pop_back();
        }
        while (!a.empty() && a.back() == 0)
            a.pop_back();
        if (a.empty())
            return false; // b divides both
        std::swap(a, b);
    }
    return b.back() != 0;
}

// The quotient by d t - n, given that n / d in lowest terms is a root. The
// quotient has integer coefficients by the lemma of Gauss.
IntegerPolynomial divide_root(const IntegerPolynomial &p, const Integer &n, const Integer &d) {
    IntegerPolynomial out(p.size() - 1);
    Integer carry = 0;
    for (std::size_t i = p.size() - 1; i > 0; --i)
        carry = out[i - 1] = (p[i] + n * carry) / d;
    return out;
}

// The sign at k / 2^m.
int sign_at(const IntegerPolynomial &p, const Integer &k, unsigned m) {
    Integer v = p.back();
    unsigned shift = 0;
    for (std::size_t i = p.size() - 1; i-- > 0;) {
        shift += m;
        v = v * k + (p[i] << shift);
    }
    return v.sign();
}

// Bernstein coefficients on an interval, times one positive number.
std::vector<Integer> bernstein_on(IntegerPolynomial p, const Dyadic &at) {
    // The power coefficients of p((k + s) / 2^m) in s, times 2^(m n).
    const std::size_t n = p.size() - 1;
    for (std::size_t i = 0; i < n; ++i)
        p[i] <<= at.m * (n - i);
    for (std::size_t pass = 0; pass < n; ++pass)
        for (std::size_t i = n; i-- > pass;)
            p[i] += at.k * p[i + 1];
    // b_i is the sum of binomial(i, j) / binomial(n, j) p_j over j.
    std::vector<Integer> binomials{1};
    Integer common = 1;
    for (std::size_t j = 1; j <= n; ++j) {
        binomials.push_back(binomials.back() * (n - j + 1) / j);
        common = lcm(common, binomials.back());
    }
    for (std::size_t j = 0; j <= n; ++j)
        p[j] *= common / binomials[j];
    for (std::size_t level = n; level-- > 0;)
        for (std::size_t i = level; i < n; ++i)
            p[i + 1] += p[i];
    return p;
}

// Bernstein coefficients on the halves of an interval, all times one power of
// two.
struct Halves {
    std::vector<Integer> left, right;
};
Halves halve(std::vector<Integer> row) {
    const std::size_t n = row.size() - 1;
    Halves out{std::vector<Integer>(n + 1), std::vector<Integer>(n + 1)};
    for (std::size_t k = 0; k <= n; ++k) {
        out.left[k] = row[0] << (n - k);
        out.right[n - k] = row[n - k] << (n - k);
        for (std::size_t j = 0; j + k < n; ++j)
            row[j] += row[j + 1];
    }
    return out;
}

unsigned sign_variations(const std::vector<Integer> &values) {
    unsigned count = 0;
    int last = 0;
    for (const auto &v : values)
        if (const int s = v.sign(); s != 0) {
            count += last && s != last;
            last = s;
        }
    return count;
}

// Descartes' rule in the Bernstein basis: the number of roots inside an
// interval is at most the sign variations of the coefficients and has the
// same parity.
class Isolator {
  public:
    struct Enclosure {
        Dyadic interval;                            // one root inside
        std::shared_ptr<const IntegerPolynomial> p; // square free and nonzero at the ends
    };
    std::vector<Enclosure> enclosures;
    std::vector<Rational> exact;

    // Needs a square free polynomial that is not zero at 0 and 1.
    void run(IntegerPolynomial p) { start(std::move(p), {}); }

  private:
    void start(IntegerPolynomial p, const Dyadic &at) {
        const auto shared = std::make_shared<const IntegerPolynomial>(std::move(p));
        visit(shared, bernstein_on(*shared, at), at);
    }

    void visit(const std::shared_ptr<const IntegerPolynomial> &p, const std::vector<Integer> &coefficients,
               const Dyadic &at) {
        const unsigned roots = sign_variations(coefficients);
        if (roots == 0)
            return;
        if (roots == 1) {
            enclosures.push_back({at, p});
            return;
        }
        if (at.m > 4096)
            throw std::runtime_error("Root isolation did not separate the roots");
        const auto [left, right] = halve(coefficients);
        if (left.back() == 0) {
            // Divide out the exact root so that no interval ends on a root.
            exact.push_back(at.middle());
            const auto rest = divide_root(*p, numerator(at.middle()), denominator(at.middle()));
            start(rest, at.left());
            start(rest, at.right());
            return;
        }
        visit(p, left, at.left());
        visit(p, right, at.right());
    }
};

} // namespace

RootSet roots01(Polynomial p, const Rational &tolerance) {
    if (tolerance <= 0)
        throw std::invalid_argument("Root tolerance must be positive");
    trim(p);
    RootSet r;
    if (p.size() == 1)
        return r;
    // The square free part has the same distinct roots, each simple.
    auto f = to_integers(p);
    if (!square_free_modulo_prime(f))
        f = to_integers(divide_polynomials(p, gcd(p, derivative(p))).first);
    // Roots at the ends of [0,1] are exact; divide them out.
    for (const int end : {0, 1})
        if (sign_at(f, end, 0) == 0) {
            r.exact.push_back(end);
            f = divide_root(f, end, 1);
        }
    if (f.size() == 2) {
        const Rational t(-f[0], f[1]);
        if (t > 0 && t < 1)
            r.exact.push_back(t);
    } else if (f.size() == 3) {
        // A square discriminant gives exact roots.
        if (const auto root = exact_sqrt(Rational(f[1] * f[1] - 4 * f[2] * f[0]))) {
            for (const Rational &t : {Rational((-f[1] - *root) / (2 * f[2])), Rational((-f[1] + *root) / (2 * f[2]))})
                if (t > 0 && t < 1 && std::find(r.exact.begin(), r.exact.end(), t) == r.exact.end())
                    r.exact.push_back(t);
            std::sort(r.exact.begin(), r.exact.end());
            return r;
        }
    }
    if (f.size() > 2) {
        Isolator isolator;
        isolator.run(std::move(f));
        r.exact.insert(r.exact.end(), isolator.exact.begin(), isolator.exact.end());
        // Splitting at an exact root leaves it as an end of its neighbours.
        const auto known = r.exact;
        const auto is_root = [&](const Rational &t) {
            return std::find(known.begin(), known.end(), t) != known.end();
        };
        unsigned narrow = 0;
        while (Rational(1, Integer(1) << narrow) > tolerance)
            ++narrow;
        // Bisect each isolating interval down to the tolerance and off the known roots.
        for (auto &[at, polynomial] : isolator.enclosures) {
            const int first = sign_at(*polynomial, at.k, at.m);
            bool hit = false;
            while (at.m < narrow || is_root(at.lower()) || is_root(at.upper())) {
                const auto right = at.right();
                const int middle = sign_at(*polynomial, right.k, right.m);
                if (middle == 0) {
                    r.exact.push_back(at.middle());
                    hit = true;
                    break;
                }
                at = middle == first ? right : at.left();
            }
            if (!hit)
                r.enclosed.push_back({at.lower(), at.upper()});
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
