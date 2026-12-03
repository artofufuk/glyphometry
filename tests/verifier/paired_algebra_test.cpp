#include <array>
#include <glyphometry/paired_clearance_verifier.hpp>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using Coefficients = std::array<Rational, 4>;

std::array<Rational, 4> bernstein(const Coefficients &a) {
    return {a[0], a[0] + a[1] / 3, a[0] + 2 * a[1] / 3 + a[2] / 3, a[0] + a[1] + a[2] + a[3]};
}

Contour roof(int edge, const Coefficients &displacement, const Coefficients &gap) {
    const auto x = bernstein(displacement), g = bernstein(gap);
    Segment arc;
    for (std::size_t i = 0; i < x.size(); ++i)
        arc.push_back({edge + x[i], 10 - g[i]});
    const auto start = arc.front(), end = arc.back();
    const Point a{start.x, -10}, b{end.x, -10};
    return {std::move(arc), {end, b}, {b, a}, {a, start}};
}

Outline mark(Rational lo, Rational hi) {
    Outline out;
    const Point a{lo, 10}, b{hi, 10}, c{hi, 11}, d{lo, 11};
    out.contours = {{{a, b}, {b, c}, {c, d}, {d, a}}};
    return out;
}

void check(const Outline &body, const PairedClearanceProof &claim, bool expected, const char *label) {
    const auto left = mark(Rational(-129, 32), -4), right = mark(4, Rational(129, 32));
    const PairedClearanceQuery q{{Rational(-1, 8), Rational(1, 8)}, 1, 32};
    std::string reason;
    const auto accepted = verification::verify_paired_clearance(body, left, right, q, claim, reason);
    if (accepted != expected)
        throw std::runtime_error(std::string(label) + ": " +
                                 (accepted ? "unexpected acceptance" : reason));
}

void irrational_singleton() {
    // Both threshold equations give t^3=1/2. Their displacements are t-3/4
    // and t+t^3-5/4. The unique feasible displacement is irrational.
    Outline body;
    body.contours = {roof(-4, {Rational(-3, 4), 1, 0, 0}, {2, 0, 0, -2}),
                     roof(4, {Rational(-5, 4), 1, 0, 1}, {Rational(1, 2), 0, 0, 1})};
    const GapInterval x{Rational(1, 32), Rational(1, 16)};
    PairedClearanceProof proof{x, {1, 1}, std::nullopt, x};
    check(body, proof, true, "cubic singleton");
    proof.feasible_outer.reset();
    check(body, proof, false, "missed irrational placement");
    proof.feasible_outer = x;
    proof.feasible_inner = GapInterval{x.lower, x.lower};
    check(body, proof, false, "spurious rational placement");
}

void nearby_conjugates() {
    // At d=0 the two values are 1 +/- e/sqrt(2). Both satisfy
    // (z-1)^2=e^2/2, so sharing an ordinate polynomial cannot establish equality.
    // The true optimum solves d+e*sqrt(d+1/2)=0 and has gap one.
    const Rational e = Rational(1) / (boost::multiprecision::cpp_int(1) << 90);
    const Coefficients d{Rational(-1, 2), 0, 1, 0};
    Outline body;
    body.contours = {roof(-4, d, {Rational(3, 2), -e, -1, 0}), roof(4, d, {Rational(1, 2), e, 1, 0})};
    const GapInterval near{-e, -e / 2};
    PairedClearanceProof proof{near, {1, 1}, std::nullopt, near};
    check(body, proof, true, "nearby algebraic roots");
    proof.optimum_x = {0, 0};
    check(body, proof, false, "incorrect conjugate");
    proof.optimum_x = near;
    proof.feasible_outer.reset();
    check(body, proof, false, "missed near-zero tangency");
    // At e=0 the ordinate is rational, its parameter irrational and its
    // ordinate resultant has a repeated root at one.
    body.contours = {roof(-4, d, {Rational(3, 2), 0, -1, 0}), roof(4, d, {Rational(1, 2), 0, 1, 0})};
    const GapInterval zero{0, 0};
    proof = {zero, {1, 1}, zero, zero};
    check(body, proof, true, "repeated resultant root");
}
} // namespace

int main() try {
    irrational_singleton();
    nearby_conjugates();
    std::cout << "cubic singleton, nearby conjugates and repeated ordinate verified\n";
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
