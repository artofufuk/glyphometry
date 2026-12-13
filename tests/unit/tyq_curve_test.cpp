#include "curve.hpp"
#include <boost/multiprecision/cpp_int.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <random>
#include <vector>

namespace {

using glyphometry::tyq::Curve;
using glyphometry::tyq::Range;
using glyphometry::tyq::evaluate;
using glyphometry::tyq::rounded_range;

int g_failures = 0;

void fail(int line, const char* msg) {
    std::cerr << "FAIL line " << line << ": " << msg << '\n';
    ++g_failures;
}

void check_range(const Curve& c, int exp_min, int exp_max, int line) {
    const Range r = rounded_range(c);
    if (r.minimum != exp_min || r.maximum != exp_max) {
        std::cerr << "FAIL line " << line << ": range {" << c[0] << "," << c[1]
                  << "," << c[2] << "," << c[3] << "} got [" << r.minimum
                  << "," << r.maximum << "] expected [" << exp_min << ","
                  << exp_max << "]\n";
        ++g_failures;
    }
}

void check_eval(const Curve& c, std::uint32_t num, std::uint32_t den,
                int expected, int line) {
    const int got = evaluate(c, num, den);
    if (got != expected) {
        std::cerr << "FAIL line " << line << ": evaluate({" << c[0] << ","
                  << c[1] << "," << c[2] << "," << c[3] << "}, " << num << ", "
                  << den << ") got " << got << " expected " << expected << '\n';
        ++g_failures;
    }
}

void check_reject(const Curve& c, std::uint32_t num, std::uint32_t den,
                  int line) {
    try {
        const int v = evaluate(c, num, den);
        std::cerr << "FAIL line " << line << ": expected throw for (" << num
                  << ", " << den << "), got " << v << '\n';
        ++g_failures;
    } catch (const std::exception&) {
    } catch (...) {
        fail(line, "unexpected non-std exception");
    }
}

int ref_eval_small(const Curve& c, std::uint32_t num, std::uint32_t den) {
    const std::int64_t u = static_cast<std::int64_t>(num);
    const std::int64_t q = static_cast<std::int64_t>(den);
    const std::int64_t v = q - u;
    const std::int64_t n = v * v * v * c[0]
                         + 3 * u * v * v * c[1]
                         + 3 * u * u * v * c[2]
                         + u * u * u * c[3];
    const std::int64_t d = q * q * q;
    const std::int64_t a = 2 * n + d;
    const std::int64_t b = 2 * d;
    std::int64_t quo = a / b;
    const std::int64_t rem = a % b;
    if (rem < 0) --quo;
    return static_cast<int>(quo);
}

void test_constant_and_linear() {
    check_range(Curve{{0, 0, 0, 0}}, 0, 0, __LINE__);
    check_range(Curve{{32767, 32767, 32767, 32767}}, 32767, 32767, __LINE__);
    check_range(Curve{{-32768, -32768, -32768, -32768}}, -32768, -32768, __LINE__);
    check_eval(Curve{{32767, 32767, 32767, 32767}}, 12345u, 67890u, 32767, __LINE__);
    check_eval(Curve{{-32768, -32768, -32768, -32768}}, 1u, 3u, -32768, __LINE__);

    const Curve pos_lin{{0, 1, 2, 3}};
    check_range(pos_lin, 0, 3, __LINE__);
    check_eval(pos_lin, 0u, 1u, 0, __LINE__);
    check_eval(pos_lin, 1u, 6u, 1, __LINE__);
    check_eval(pos_lin, 1u, 2u, 2, __LINE__);
    check_eval(pos_lin, 5u, 6u, 3, __LINE__);
    check_eval(pos_lin, 1u, 1u, 3, __LINE__);

    const Curve neg_lin{{0, -1, -2, -3}};
    check_range(neg_lin, -3, 0, __LINE__);
    check_eval(neg_lin, 1u, 6u, 0, __LINE__);
    check_eval(neg_lin, 1u, 2u, -1, __LINE__);
    check_eval(neg_lin, 5u, 6u, -2, __LINE__);

    const Curve full_lin{{-32768, -10923, 10922, 32767}};
    check_range(full_lin, -32768, 32767, __LINE__);
    check_eval(full_lin, 0u, 1u, -32768, __LINE__);
    check_eval(full_lin, 1u, 2u, 0, __LINE__);
    check_eval(full_lin, 1u, 1u, 32767, __LINE__);

    const Curve rev_lin{{32767, 10922, -10923, -32768}};
    check_range(rev_lin, -32768, 32767, __LINE__);
    check_eval(rev_lin, 1u, 2u, 0, __LINE__);
}

void test_quadratic_degenerate() {
    const Curve q_pos{{0, 2, 2, 0}};
    check_range(q_pos, 0, 2, __LINE__);
    check_eval(q_pos, 1u, 2u, 2, __LINE__);
    check_eval(q_pos, 499u, 1000u, 1, __LINE__);
    check_eval(q_pos, 501u, 1000u, 1, __LINE__);

    const Curve q_neg{{0, -2, -2, 0}};
    check_range(q_neg, -1, 0, __LINE__);
    check_eval(q_neg, 1u, 2u, -1, __LINE__);

    // Sharp off-center quadratic ties and adjacent non-ties.
    const Curve q_pos_tie{{0, 100, -4800, -14700}};
    check_range(q_pos_tie, -14700, 2, __LINE__);
    check_eval(q_pos_tie, 1u, 100u, 2, __LINE__);
    check_eval(q_pos_tie, 99u, 10000u, 1, __LINE__);

    const Curve q_pos_below{{0, 100, -4801, -14703}};
    check_range(q_pos_below, -14703, 1, __LINE__);
    check_eval(q_pos_below, 50u, 5001u, 1, __LINE__);

    const Curve q_neg_tie{{0, -100, 4800, 14700}};
    check_range(q_neg_tie, -1, 14700, __LINE__);
    check_eval(q_neg_tie, 1u, 100u, -1, __LINE__);

    const Curve q_neg_below{{0, -100, 4799, 14697}};
    check_range(q_neg_below, -2, 14697, __LINE__);
    check_eval(q_neg_below, 50u, 4999u, -2, __LINE__);

    // Vertex at endpoints or outside [0, 1].
    check_range(Curve{{0, 0, 10, 30}}, 0, 30, __LINE__);
    check_range(Curve{{30, 10, 0, 0}}, 0, 30, __LINE__);
    check_range(Curve{{0, 10, 30, 60}}, 0, 60, __LINE__);
    check_range(Curve{{60, 30, 10, 0}}, 0, 60, __LINE__);

    // Extreme int16 quadratics.
    check_range(Curve{{-32768, 32767, 32767, -32768}}, -32768, 16383, __LINE__);
    check_range(Curve{{32767, -32768, -32768, 32767}}, -16384, 32767, __LINE__);
    check_range(Curve{{-32768, 32766, 32766, -32768}}, -32768, 16383, __LINE__);
    check_range(Curve{{32766, -32768, -32768, 32766}}, -16384, 32766, __LINE__);
}

void test_cubic_degenerate_derivatives() {
    // Discriminant < 0 (strictly monotonic).
    check_range(Curve{{0, 10, 10, 40}}, 0, 40, __LINE__);
    check_range(Curve{{40, 10, 10, 0}}, 0, 40, __LINE__);

    // Discriminant == 0 (horizontal inflection).
    check_range(Curve{{0, 1, 0, 1}}, 0, 1, __LINE__);
    check_eval(Curve{{0, 1, 0, 1}}, 1u, 2u, 1, __LINE__);
    check_range(Curve{{1, 0, 1, 0}}, 0, 1, __LINE__);
    check_range(Curve{{-32768, 32767, -32768, 32767}}, -32768, 32767, __LINE__);
    check_range(Curve{{32767, -32768, 32767, -32768}}, -32768, 32767, __LINE__);
    check_range(Curve{{0, 0, 0, 10}}, 0, 10, __LINE__);
    check_range(Curve{{10, 10, 10, 0}}, 0, 10, __LINE__);

    // Stationary points on boundaries 0 and 1.
    check_range(Curve{{0, 0, 10, 10}}, 0, 10, __LINE__);
    check_range(Curve{{10, 10, 0, 0}}, 0, 10, __LINE__);

    // Both stationary points strictly outside [0, 1].
    check_range(Curve{{0, -4, -9, -13}}, -13, 0, __LINE__);
    check_range(Curve{{0, 4, 9, 13}}, 0, 13, __LINE__);
}

void test_cubic_stationary_ties() {
    // Exact half-integer at t = 1/2 (second root t = 2 outside).
    const Curve pos_half{{0, 8, 6, 2}};
    check_range(pos_half, 0, 6, __LINE__);
    check_eval(pos_half, 1u, 2u, 6, __LINE__);
    check_eval(pos_half, 499u, 1000u, 5, __LINE__);

    const Curve neg_half{{0, -8, -6, -2}};
    check_range(neg_half, -5, 0, __LINE__);
    check_eval(neg_half, 1u, 2u, -5, __LINE__);

    // Non-dyadic stationary roots t = 1/6 (+3.5) and t = 5/6 (-12.5).
    const Curve both_ties{{0, 15, -24, -9}};
    check_range(both_ties, -12, 4, __LINE__);
    check_eval(both_ties, 1u, 6u, 4, __LINE__);
    check_eval(both_ties, 5u, 6u, -12, __LINE__);
    check_eval(both_ties, 166u, 1000u, 3, __LINE__);
    check_eval(both_ties, 167u, 1000u, 3, __LINE__);

    // Negation reverses tie asymmetry: t = 1/6 (-3.5 -> -3), t = 5/6 (+12.5 -> 13).
    const Curve both_ties_neg{{0, -15, 24, 9}};
    check_range(both_ties_neg, -3, 13, __LINE__);
    check_eval(both_ties_neg, 1u, 6u, -3, __LINE__);
    check_eval(both_ties_neg, 5u, 6u, 13, __LINE__);
}

void test_irrational_extrema() {
    // Symmetric S-curves with roots 1/2 +/- sqrt(3)/6.
    check_range(Curve{{0, 100, -100, 0}}, -29, 29, __LINE__);
    check_range(Curve{{0, -100, 100, 0}}, -29, 29, __LINE__);
    check_range(Curve{{0, 26, -26, 0}}, -8, 8, __LINE__);
    check_range(Curve{{0, 19, -19, 0}}, -5, 5, __LINE__);

    // Pell-equation near-ties on both sides of half-integers.
    check_range(Curve{{0, 5042, -5042, 0}}, -1456, 1456, __LINE__);
    check_range(Curve{{0, -5042, 5042, 0}}, -1456, 1456, __LINE__);
    check_range(Curve{{0, 13775, -13775, 0}}, -3976, 3976, __LINE__);
    check_range(Curve{{0, -13775, 13775, 0}}, -3976, 3976, __LINE__);

    // Single irrational minimum at t = sqrt(6) - 2, value k*(29 - 12*sqrt(6)).
    check_range(Curve{{10, -10, -10, 20}}, -4, 20, __LINE__);
    check_range(Curve{{245, -245, -245, 490}}, -96, 490, __LINE__);
    check_range(Curve{{179, -179, -179, 358}}, -71, 358, __LINE__);
    check_range(Curve{{-245, 245, 245, -490}}, -490, 96, __LINE__);
    check_range(Curve{{-179, 179, 179, -358}}, -358, 71, __LINE__);
}

void test_extrema_between_samples() {
    // Peak at t = 149/65983 (~0.002258) rounds to 1 while every k/1024 sample is <= 0.
    const Curve narrow_pos{{0, 149, -32768, -32768}};
    check_range(narrow_pos, -32768, 1, __LINE__);
    check_eval(narrow_pos, 149u, 65983u, 1, __LINE__);
    for (std::uint32_t k = 0; k <= 1024u; ++k) {
        if (evaluate(narrow_pos, k, 1024u) > 0) {
            fail(__LINE__, "expected all 1024-grid samples <= 0");
            break;
        }
    }

    // Just below threshold: max at t = 37/16495 is ~0.4976 -> 0.
    const Curve narrow_below{{0, 148, -32768, -32768}};
    check_range(narrow_below, -32768, 0, __LINE__);
    check_eval(narrow_below, 37u, 16495u, 0, __LINE__);

    // Irrational peak between 1/1024 samples + second irrational root near 1.
    check_range(Curve{{0, 149, -32768, -32767}}, -32767, 1, __LINE__);

    // Reversed peak near t = 1.
    check_range(Curve{{-32768, -32768, 149, 0}}, -32768, 1, __LINE__);

    // Narrow negative dip between 1/1024 samples: min at t = 149/65981 is -1.
    const Curve narrow_neg{{0, -149, 32767, 32767}};
    check_range(narrow_neg, -1, 32767, __LINE__);
    check_eval(narrow_neg, 149u, 65981u, -1, __LINE__);
    for (std::uint32_t k = 0; k <= 1024u; ++k) {
        if (evaluate(narrow_neg, k, 1024u) < 0) {
            fail(__LINE__, "expected all 1024-grid samples >= 0");
            break;
        }
    }
}

void test_max_uint32_and_rejections() {
    constexpr std::uint32_t M = std::numeric_limits<std::uint32_t>::max();
    constexpr std::uint32_t EVEN = M - 1u;
    constexpr std::uint32_t HALF = M / 2u;

    const Curve ext{{-32768, 123, -456, 32767}};
    check_eval(ext, 0u, M, -32768, __LINE__);
    check_eval(ext, M, M, 32767, __LINE__);

    const Curve lin_p{{0, 1, 2, 3}};
    check_eval(lin_p, 1u, M, 0, __LINE__);
    check_eval(lin_p, M - 1u, M, 3, __LINE__);
    check_eval(lin_p, HALF, M, 1, __LINE__);
    check_eval(lin_p, HALF + 1u, M, 2, __LINE__);
    check_eval(lin_p, HALF, EVEN, 2, __LINE__);
    check_eval(lin_p, HALF - 1u, EVEN, 1, __LINE__);

    const Curve lin_n{{0, -1, -2, -3}};
    check_eval(lin_n, HALF, M, -1, __LINE__);
    check_eval(lin_n, HALF + 1u, M, -2, __LINE__);
    check_eval(lin_n, HALF, EVEN, -1, __LINE__);
    check_eval(lin_n, HALF + 1u, EVEN, -2, __LINE__);

    // Sub-double precision: 1.5 - 6 / (2^32 - 2)^2 (~1.5 - 3.25e-19) -> 1.
    const Curve q_pos{{0, 2, 2, 0}};
    check_eval(q_pos, HALF, EVEN, 2, __LINE__);
    check_eval(q_pos, HALF - 1u, EVEN, 1, __LINE__);
    check_eval(q_pos, HALF + 1u, EVEN, 1, __LINE__);

    const Curve q_neg{{0, -2, -2, 0}};
    check_eval(q_neg, HALF, EVEN, -1, __LINE__);
    check_eval(q_neg, HALF - 1u, EVEN, -1, __LINE__);

    // Sub-long-double precision: -0.5 +/- 262140 / (8 * M^3) (~4.13e-25).
    const Curve inflect{{-32768, 32767, -32768, 32767}};
    check_eval(inflect, HALF, M, -1, __LINE__);
    check_eval(inflect, HALF + 1u, M, 0, __LINE__);
    check_eval(inflect, HALF, EVEN, 0, __LINE__);

    // Invalid argument rejections.
    check_reject(ext, 0u, 0u, __LINE__);
    check_reject(ext, 1u, 0u, __LINE__);
    check_reject(ext, M, 0u, __LINE__);
    check_reject(ext, 2u, 1u, __LINE__);
    check_reject(ext, 100u, 99u, __LINE__);
    check_reject(ext, M, 1u, __LINE__);
    check_reject(ext, M, M - 1u, __LINE__);
}

void test_wide_reference() {
    // Use unbounded de Casteljau interpolation, with no rounding at intermediate levels.
    using boost::multiprecision::cpp_int;
    std::mt19937 rng(0x747971u);
    for (unsigned i = 0; i < 4096; ++i) {
        Curve c{};
        for (auto &value : c)
            value = static_cast<std::int16_t>(static_cast<int>(rng() & 65535u) - 32768);
        const std::uint32_t den = rng() | 0x80000000u;
        const std::uint32_t num = rng() % den;
        std::array<cpp_int, 4> v{c[0], c[1], c[2], c[3]};
        cpp_int divisor = 1;
        for (unsigned width = 3; width; --width) {
            for (unsigned j = 0; j < width; ++j)
                v[j] = (den - num) * v[j] + num * v[j + 1];
            divisor *= den;
        }
        const int value = evaluate(c, num, den);
        const cpp_int residual = 2 * (v[0] - value * divisor);
        const auto range = rounded_range(c);
        if (residual < -divisor || residual >= divisor || value < range.minimum || value > range.maximum)
            fail(__LINE__, "wide rational reference mismatch");
    }
}

void test_invariants() {
    const std::vector<Curve> curves = {
        Curve{{0, 0, 0, 0}},
        Curve{{0, 2, 2, 0}},
        Curve{{0, -2, -2, 0}},
        Curve{{0, 8, 6, 2}},
        Curve{{0, 15, -24, -9}},
        Curve{{0, -15, 24, 9}},
        Curve{{0, 5042, -5042, 0}},
        Curve{{0, 13775, -13775, 0}},
        Curve{{245, -245, -245, 490}},
        Curve{{179, -179, -179, 358}},
        Curve{{0, 149, -32768, -32767}},
        Curve{{0, 32767, -32768, 0}},
        Curve{{-32768, 32767, -32768, 32767}},
        Curve{{-32768, 32767, 32767, -32768}},
        Curve{{32767, -32768, -32768, 32767}},
    };

    const std::array<std::uint32_t, 5> dens{{1u, 2u, 3u, 6u, 37u}};
    for (const Curve& c : curves) {
        const Range r = rounded_range(c);
        const auto [mn, mx] = std::minmax_element(c.begin(), c.end());
        if (r.minimum > r.maximum || r.minimum < *mn || r.maximum > *mx ||
            r.minimum > c[0] || r.maximum < c[0] ||
            r.minimum > c[3] || r.maximum < c[3]) {
            fail(__LINE__, "range violates convex hull or endpoint bounds");
        }

        // Reversal symmetry: t -> 1 - t.
        const Curve rev{{c[3], c[2], c[1], c[0]}};
        const Range rr = rounded_range(rev);
        if (rr.minimum != r.minimum || rr.maximum != r.maximum) {
            fail(__LINE__, "reversal symmetry violated");
        }

        // Shift invariance when safe.
        if (*mn >= -30000 && *mx <= 30000) {
            const std::array<int, 3> shifts{{-123, 1, 77}};
            for (const int shift : shifts) {
                const Curve shifted{{
                    static_cast<std::int16_t>(c[0] + shift),
                    static_cast<std::int16_t>(c[1] + shift),
                    static_cast<std::int16_t>(c[2] + shift),
                    static_cast<std::int16_t>(c[3] + shift)
                }};
                const Range sr = rounded_range(shifted);
                if (sr.minimum != r.minimum + shift || sr.maximum != r.maximum + shift) {
                    fail(__LINE__, "shift invariance violated");
                }
            }
        }

        // Cross-check evaluate against int64 reference and range containment.
        for (const std::uint32_t q : dens) {
            for (std::uint32_t u = 0; u <= q; ++u) {
                const int val = evaluate(c, u, q);
                const int ref = ref_eval_small(c, u, q);
                if (val != ref) {
                    fail(__LINE__, "evaluate mismatch vs int64 reference");
                }
                if (val < r.minimum || val > r.maximum) {
                    fail(__LINE__, "evaluated value outside rounded_range");
                }
                if (evaluate(rev, q - u, q) != val) {
                    fail(__LINE__, "evaluate reversal symmetry violated");
                }
            }
        }
    }
}

} // namespace

int main() {
    test_constant_and_linear();
    test_quadratic_degenerate();
    test_cubic_degenerate_derivatives();
    test_cubic_stationary_ties();
    test_irrational_extrema();
    test_extrema_between_samples();
    test_max_uint32_and_rejections();
    test_wide_reference();
    test_invariants();
    return g_failures == 0 ? 0 : 1;
}
