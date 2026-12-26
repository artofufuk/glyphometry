#include <glyphometry/glyph_math.hpp>
#include <glyphometry/joins.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using namespace glyphometry;
using Masters = std::array<Outline, 4>;

void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

// A single cubic, with its only join at the origin.
Outline loop(Point in, Point out) {
    Outline shape;
    shape.contours = {{{Point{}, out, {-in.x, -in.y}, Point{}}}};
    return shape;
}

DesignCell cell(const Masters &m) { return {m[0], m[1], m[2], m[3]}; }

JoinFinding single(const Masters &m, JoinFault fault, const JoinOptions &options = {}) {
    const auto result = audit_joins(cell(m), options);
    check(result.audit && result.audit->findings.size() == 1 && result.stats.certificate_pieces == 1,
          "expected one finding");
    const auto &issue = result.audit->findings.front();
    check(issue.fault == fault && issue.contour == 0 && issue.segment == 0, "wrong join or fault");
    check(issue.peak_tangent.has_value() == (fault == JoinFault::kink), "angle availability");
    return issue;
}

// Two encodings of the very same cubic arch, following the subdivision
// example in Levien, From Spiral to Spline, figure 10.12.
void split_positions() {
    const Segment arch{{0, 0}, {0, 3}, {3, 3}, {3, 0}};
    const auto encode = [&](const Rational &t) {
        const auto [left, right] = split(arch, t);
        Outline shape;
        shape.contours = {{left, right, {arch.back(), arch.front()}}};
        return shape;
    };
    const auto a = encode(Rational(1, 3)), b = encode(Rational(2, 3));
    check(signed_area(a) == signed_area(b), "subdivision changed source area");
    const DesignCell blend{a, b, a, b};
    const auto audit = audit_joins(blend).audit.value();
    check(audit.findings.size() == 1 && audit.outside_corners == 2, "subdivision join");
    const auto &issue = audit.findings.front();
    check(issue.segment == 1 && issue.fault == JoinFault::kink, "wrong subdivision join");
    // For z = u(1-u), |cross|/dot = 72z/(50-65z), maximal at u=1/2.
    const Rational peak(8, 15);
    check(issue.peak_tangent->lower <= peak && issue.peak_tangent->upper >= peak, "subdivision peak");
    check(audit_joins(blend, {peak}).audit.value().within == 1, "exact subdivision limit");
    check(audit_joins({a, a, a, a}).audit.value().within == 1, "common split parameter");
}

void interior_peak() {
    Masters m;
    for (int u = 0; u <= 1; ++u)
        for (int v = 0; v <= 1; ++v) {
            const int x = 4 * (u + v) - 2, y = 16 * u * v;
            const Point p{}, b{1, x + y}, c{0, 50}, a{-1, -x};
            m[u + 2 * v].contours = {{{p, b}, {b, c}, {c, a}, {a, p}}};
        }
    const auto model = area_model(cell(m));
    check(model.model && model.model->total.classify(50) == AreaRelation::equal, "constant area");
    // At fixed s = u+v the turn increases with uv. On u=v the
    // difference dot - cross factors as (2s-1)^2 (4s+5).
    const JoinOptions options{Rational(1, 2), 16};
    const auto issue = single(m, JoinFault::kink, options);
    for (auto axis : {issue.location.u, issue.location.v})
        check(axis.lower == Rational(1, 4) && axis.upper == axis.lower, "interior witness");
    const auto peak = *issue.peak_tangent;
    check(peak.upper == 1 && peak.lower == 1, "tight bound on peak");
    const auto exact = audit_joins(cell(m), {1});
    check(exact.audit && exact.audit->within == 1 && exact.audit->outside_corners == 3 &&
          exact.audit->findings.empty(), "allow equality at isolated maximum");
    Rational delta = 1;
    for (int i = 0; i < 100; ++i)
        delta /= 2;
    (void)single(m, JoinFault::kink, {1 - delta, 0});
    for (auto &master : m)
        for (auto &segment : master.contours[0]) {
            segment = elevate(elevate(segment));
            for (auto &p : segment)
                p = {13 - 7 * p.y, 7 * p.x - 32};
        }
    std::swap(m[0], m[1]);
    std::swap(m[2], m[3]);
    const auto reversed = single(m, JoinFault::kink, options);
    const Rational u = 1 - reversed.location.u.lower, v = reversed.location.v.lower;
    const Rational x = 4 * (u + v) - 2, y = 16 * u * v;
    check(reversed.peak_tangent->upper == 1 && 2 * y > 1 + x * (x + y),
          "degree elevation, similarity and axis reversal");
}

void regularity() {
    // Cross = -u(1-u)v(1-v). The entire boundary is smooth.
    const Outline horizontal = loop({1, 0}, {1, 0});
    const Outline slope = loop({1, 1}, {1, 1});
    const Outline longer = loop({1, 0}, {2, 0});
    const Masters smooth_edges{horizontal, slope, longer, horizontal};
    const auto kink = single(smooth_edges, JoinFault::kink);
    check(kink.location.u.lower == Rational(1, 2) && kink.location.v.lower == Rational(1, 2) &&
          kink.peak_tangent->upper >= Rational(1, 21), "interior loss of G1");
    for (const auto &edge : {slope, longer}) {
        const auto proof = audit_joins({horizontal, edge, edge, horizontal});
        check(proof.audit && proof.audit->within == 1, "regular joins");
    }
    Masters stops;
    for (int u = 0; u <= 1; ++u)
        for (int v = 0; v <= 1; ++v) {
            const Point p{u + v - 1, 8 * u * v - 1};
            stops[u + 2 * v] = loop(p, p);
        }
    const auto zero = single(stops, JoinFault::stationary_incoming);
    const auto &[x, y] = zero.location;
    check(x.upper - x.lower <= Rational(1, 1048576) && y.upper - y.lower <= Rational(1, 1048576) &&
          x.lower + y.lower <= 1 && x.upper + y.upper >= 1 &&
          8 * x.lower * y.lower <= 1 && 8 * x.upper * y.upper >= 1, "irrational stationary point");
    const auto a = loop({-1, 1}, {-1, 1}), b = loop({0, -1}, {0, -2});
    const auto c = loop({1, 1}, {1, 1});
    // Along u+v=1, scaling the off-diagonal outgoing handles
    // makes only the incoming field vanish. Swap to test outgoing.
    (void)single({a, loop({0, -2}, {0, -1}), loop({0, -2}, {0, -1}), c}, JoinFault::stationary_outgoing);
    (void)single({a, b, b, c}, JoinFault::stationary_incoming);
    const auto left = loop({1, 0}, {4, 0}), right = loop({-4, 1}, {-4, 1});
    const auto turn = single({left, right, left, right}, JoinFault::nonacute);
    const auto d = [](const Rational &u) -> Rational { return (1 - 5*u) * (4 - 8*u) + u*u; };
    check(d(turn.location.u.lower) * d(turn.location.u.upper) <= 0, "right angle bracket");
}

// Endpoint derivatives measured at the four Archivo corners in docs/validation.md.
// Common positive degree factors cancel. Embed the vectors in single joins.
void archivo() {
    const Masters won{loop({46, -334}, {8, -56}), loop({29, -314}, {2, -20}),
                      loop({98, -423}, {10, -44}), loop({64, -427}, {8, -52})};
    const auto kink = single(won, JoinFault::kink, {Rational(1, 100), 20});
    const auto &[u, v] = kink.location;
    check(u.lower == u.upper && u.lower == Rational(1, 2) && v.lower == 0 && v.upper == 0, "won witness");
    const auto &peak = *kink.peak_tangent;
    check(peak.lower > Rational(10, 641) && peak.upper - peak.lower <= Rational(1, 1048576),
          "peak exceeds the observed turn");
    const auto a = loop({138, 0}, {138, 0}), b = loop({-100, 0}, {-84, 0});
    const auto c = loop({110, 0}, {110, 0});
    const auto stop = single({a, b, c, b}, JoinFault::stationary_incoming);
    const auto &[x, y] = stop.location;
    check(x.lower == x.upper && x.lower == Rational(69, 119) && y.lower == 0 && y.upper == 0,
          "intersection symbol exact stationary edge");
}

void contracts() {
    const auto a = loop({1, 0}, {1, 0}), b = loop({0, 1}, {0, 4});
    const auto corner = loop({1, 0}, {-1, 0}), stopped = loop({}, {1, 0});
    const auto excluded = audit_joins({corner, a, b, stopped});
    check(excluded.audit && excluded.audit->stationary_corners == 1 && !excluded.audit->outside_corners,
          "stationary master takes precedence");
    const Outline empty;
    check(audit_joins({empty, empty, empty, empty}).audit.has_value(), "empty glyph");
    check(audit_joins({empty, a, b, a}).stop_reason == StopReason::incompatible_masters, "incompatible cells");
    const DesignCell blend{a, b, a, b};
    for (JoinOptions o : {JoinOptions{-1}, JoinOptions{0, 65}}) {
        try {
            (void)audit_joins(blend, o);
            check(false, "invalid options");
        } catch (const std::invalid_argument &) {}
    }
    ComparisonLimits limits;
    limits.max_certificate_pieces = 0;
    check(audit_joins(blend, {1}, limits).audit.has_value(), "no findings budget needed");
    const auto no_room = audit_joins(blend, {}, limits);
    check(!no_room.audit && no_room.stop_reason == StopReason::certificate_limit, "output limit");
    limits = {};
    limits.max_work = audit_joins(blend).stats.work - 1;
    const auto stopped_work = audit_joins(blend, {}, limits);
    check(!stopped_work.audit && stopped_work.stop_reason == StopReason::work_limit, "no partial audit");
    std::stop_source source;
    source.request_stop();
    check(audit_joins(blend, {}, {}, source.get_token()).stop_reason == StopReason::cancelled, "cancelled");
}

Rational ratio(const Outline &shape) {
    const auto &curve = shape.contours[0][0];
    const auto a = tangent(curve, 1), b = tangent(curve, 0);
    return abs(a.x*b.y - a.y*b.x) / (a.x*b.x + a.y*b.y);
}

void grid() {
    std::mt19937 engine(1234);
    // Slopes in [-1/2,1/2] ensure all interpolated turns are acute.
    const auto handle = [&]() -> Point {
        const int x = static_cast<int>(engine() % 9) + 2;
        return {x, Rational(static_cast<int>(engine() % (2*x + 1)) - x, 2)};
    };
    unsigned kinks = 0;
    for (int n = 0; n < 384; ++n) {
        Masters m;
        Rational limit = 0;
        for (auto &outline : m) {
            const auto a = handle(), b = handle();
            outline = loop(a, b);
            limit = std::max(limit, ratio(outline));
        }
        const auto result = audit_joins(cell(m), {limit, 12});
        check(result.audit && !result.audit->outside_corners && !result.audit->stationary_corners, "acute masters");
        const auto observed = [&](Rational u, Rational v) {
            const auto ab = interpolate(m[0], m[1], u), cd = interpolate(m[2], m[3], u);
            return ratio(interpolate(ab.value(), cd.value(), v).value());
        };
        Rational upper = limit;
        if (!result.audit->findings.empty()) {
            ++kinks;
            const auto &issue = result.audit->findings.front();
            upper = issue.peak_tangent.value().upper;
            const auto &[u, v] = issue.location;
            if (u.lower == u.upper && v.lower == v.upper) {
                const auto t = observed(u.lower, v.lower);
                check(t > limit && t <= upper, "invalid exact witness");
            }
        }
        for (int i = 0; i <= 8; ++i)
            for (int j = 0; j <= 8; ++j)
                check(observed(Rational(i, 8), Rational(j, 8)) <= upper, "sample above reported bound");
    }
    check(kinks > 0 && kinks < 384, "grid exercises both verdicts");
}

} // namespace

int main() {
    try {
        split_positions();
        interior_peak();
        regularity();
        archivo();
        contracts();
        grid();
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
