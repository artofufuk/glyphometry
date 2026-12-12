#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/sweep.hpp>
#ifdef GLYPHOMETRY_TEST_VERIFY
#include <glyphometry/sweep_verifier.hpp>
#endif

#include <algorithm>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using namespace glyphometry;

void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

Outline box(int x, int y, int w = 1, int h = 1) {
    const Point a{x, y}, b{x + w, y}, c{x + w, y + h}, d{x, y + h};
    Outline o;
    o.contours = {{{a, b}, {b, c}, {c, d}, {d, a}}};
    return o;
}

Outline path(Segment s) {
    Outline o;
    o.contours = {{s, {s.back(), s.front()}}};
    return o;
}

SweepCertificate checked(OutlineMotion a, OutlineMotion b, SweepOptions options = {}) {
    auto result = sweep_clearance(a, b, options);
    if (!result.target_met) {
        std::cerr << "sweep status " << int(result.status) << ", work " << result.stats.work << ", leaves "
                  << result.stats.certificate_pieces << '\n';
        if (result.certificate)
            std::cerr << "distance squared " << result.certificate->distance2.lower << " to "
                      << result.certificate->distance2.upper << '\n';
        throw std::runtime_error("missing sweep bounds");
    }
    auto &proof = *result.certificate;
    const auto d = proof.distance(48);
    check(d.lower * d.lower <= proof.distance2.lower && d.upper * d.upper >= proof.distance2.upper &&
              d.upper - d.lower <= options.tolerance + Rational(1, 1LL << 47),
          "outward distance rounding");
#ifdef GLYPHOMETRY_TEST_VERIFY
    auto verdict = verification::verify_sweep(a, b, proof);
    if (!verdict.accepted)
        throw std::runtime_error(verdict.reason);
#endif
    return std::move(proof);
}

void hidden_contact() {
    const auto base = box(0, 0), from = box(0, 2), to = box(3, -1);
    for (int i = 0; i <= 16; ++i) {
        const auto instance = interpolate(from, to, Rational(i, 16));
        check(instance && curve_distance(base, *instance)->lower > 0, "grid detected unexpected contact");
    }
    const auto proof = checked({base, base}, {from, to}, {0});
    check(proof.distance2 == MeasureInterval{0, 0} && proof.witness.axis == Rational(1, 3) &&
              proof.witness.point_left == Point{1, 1} && proof.witness.point_right == Point{1, 1},
          "isolated tangency");
    const auto reverse = checked({to, from}, {base, base}, {0});
    check(reverse.witness.axis == Rational(2, 3), "axis reversal");

    // Independent swept sets overlap, but the two shapes always move together.
    const auto far = box(100, 0), other = box(5, 0), other_far = box(105, 0);
    const auto sync = checked({base, far}, {other, other_far}, {0});
    check(sync.distance2 == MeasureInterval{16, 16} && sync.compare(4) == SweepDecision::within &&
              sync.compare(3) == SweepDecision::clear,
          "shared time was lost");
    const auto enclosing = box(-2, -2, 5, 5);
    check(checked({base, base}, {enclosing, enclosing}).distance2 == MeasureInterval{4, 4},
          "boundary distance inside a filled region");
}

void curves() {
    const auto origin = path({{0, 0}, {0, 0}});
    // d^2 = ((1-u)^2 + u^2) ((1-t)^2 + t^2). Its minimum is 1/4.
    const auto p = path({{1, 0}, {0, 1}}), q = path({{0, 1}, {-1, 0}});
    const auto proof = checked({p, q}, {origin, origin}, {0});
    check(proof.distance2 == MeasureInterval{Rational(1, 4), Rational(1, 4)} &&
              proof.witness.axis == Rational(1, 2),
          "rotating edge minimum");
    check(std::any_of(proof.partition.begin(), proof.partition.end(),
                      [](auto v) { return v.step == SweepStep::split_axis; }),
          "axis subdivision missing");
    check(std::any_of(proof.partition.begin(), proof.partition.end(),
                      [](auto v) { return v.step == SweepStep::bernstein; }),
          "squared distance bound missing");

    // (3u-1, 2+(3u-1)^2) has its unique lowest point at u=1/3.
    const Segment parabola{{-1, 3}, {Rational(1, 2), 0}, {2, 6}};
    const auto start = path({{-1, 0}, {-1, 0}}), end = path({{2, 0}, {2, 0}});
    for (const auto &arc : {parabola, elevate(parabola)}) {
        const auto curve = path(arc);
        const auto m = checked({start, end}, {curve, curve}, {Rational(1, 1000000)});
        check(m.distance2.lower <= 4 && m.distance2.upper >= 4 &&
                  m.compare(Rational(1999, 1000)) == SweepDecision::clear &&
                  m.compare(Rational(2001, 1000)) == SweepDecision::within,
              "non-dyadic curved minimum");
    }
    const auto coarse = sweep_clearance({p, q}, {origin, origin}, {0, 0});
    check(coarse.certificate && !coarse.target_met && coarse.certificate->compare(0) == SweepDecision::undecided,
          "depth cap promoted uncertainty to contact");
#ifdef GLYPHOMETRY_TEST_VERIFY
    check(verification::verify_sweep({p, q}, {origin, origin}, *coarse.certificate).accepted,
          "valid coarse enclosure rejected");
#endif
}

// For translating congruent rectangles use independent piecewise quadratics.
// In the relative frame clamp each component against the overlap interval.
Rational rectangle_oracle(int x, int y, int dx, int dy, int w, int h) {
    std::vector<Rational> knots{0, 1};
    auto add = [&](int position, int speed, int radius) {
        if (!speed)
            return;
        for (int edge : {-radius, radius}) {
            const Rational t = Rational(edge - position) / speed;
            if (t > 0 && t < 1)
                knots.push_back(t);
        }
    };
    add(x, dx, w);
    add(y, dy, h);
    std::sort(knots.begin(), knots.end());
    std::optional<Rational> best;
    for (std::size_t i = 1; i < knots.size(); ++i) {
        const auto &a = knots[i - 1], &b = knots[i];
        const Rational t = (a + b) / 2;
        auto line = [&](int position, int speed, int radius) -> Point {
            const Rational at = position + speed * t;
            if (at < -radius)
                return {position + radius, speed};
            if (at > radius)
                return {position - radius, speed};
            return {};
        };
        const auto u = line(x, dx, w), v = line(y, dy, h);
        const Rational norm = u.y * u.y + v.y * v.y;
        if (!norm && u.x == 0 && v.x == 0)
            return 0;
        const Rational s = norm == 0 ? a : std::clamp<Rational>(-(u.x * u.y + v.x * v.y) / norm, a, b);
        const Rational rx = u.x + s * u.y, ry = v.x + s * v.y, value = rx * rx + ry * ry;
        if (!best || value < *best)
            best = value;
    }
    return *best;
}

void translations() {
    std::mt19937 random(76123);
    const auto coord = [&] { return static_cast<int>(random() % 41) - 20; };
    for (int i = 0; i < 128; ++i) {
        const int x = coord(), y = coord(), dx = coord(), dy = coord(), mx = coord(), my = coord();
        const int w = 1 + random() % 6, h = 1 + random() % 6;
        const auto a = box(0, 0, w, h), b = box(mx, my, w, h);
        const auto c = box(x, y, w, h), d = box(x + dx + mx, y + dy + my, w, h);
        const auto expected = rectangle_oracle(x, y, dx, dy, w, h);
        const auto proof = checked({a, b}, {c, d}, {0});
        check(proof.distance2 == MeasureInterval{expected, expected}, "rectangle oracle mismatch");
    }
}

// A true cubic with y = base + sign*(u-r)^2*(1+k*u). Its closing
// chord stays strictly on the same side of the supporting horizontal.
Outline cubic(const Rational &r, const Rational &shift, const Rational &base, int sign, int k) {
    const Rational a = r * r, b = -r * (1 - r), c = (1 - r) * (1 - r);
    const std::array<Rational, 4> y{a, (2 * b + (k + 1) * a) / 3, (c + 2 * (k + 1) * b) / 3, (k + 1) * c};
    Segment s;
    for (unsigned i = 0; i < 4; ++i)
        s.push_back({shift + Rational(i, 3), base + sign * y[i]});
    return path(std::move(s));
}

void moving_cubics() {
    // Endpoints change the cubic coefficient and the horizontal offset.
    // The supporting lines prove a gap h for all t. The extrema align
    // only at t=tau, proving attainability by a separate construction.
    for (int i = 1; i <= 24; ++i) {
        const Rational r(i, 29), s(1 + (7 * i) % 25, 27), tau(1 + (11 * i) % 24, 25), h(1 + i % 7, 3);
        const auto a = cubic(r, 0, 0, -1, 1), b = cubic(r, 0, 0, -1, 3);
        const auto c = cubic(s, r - s - tau, h, 1, 4), d = cubic(s, r - s + 1 - tau, h, 1, 1);
        const auto m = checked({a, b}, {c, d}, {Rational(1, 4096)});
        check(m.distance2.lower <= h * h && m.distance2.upper >= h * h,
              "missed analytic minimum between moving cubics");
        check(abs(m.witness.axis - tau) < Rational(1, 10), "incorrect cubic witness region");
    }
}

void failures() {
    const auto a = box(0, 0), b = box(3, 1);
    auto bad = a;
    bad.contours[0].pop_back();
    check(sweep_clearance({a, bad}, {b, b}).status == SweepStatus::invalid_input, "open contour accepted");
    bad = a;
    bad.units_per_em = 2048;
    check(sweep_clearance({a, a}, {bad, bad}).status == SweepStatus::incompatible_masters, "wrong grid");
    bad = a;
    bad.contours.front().front() = elevate(bad.contours.front().front());
    check(sweep_clearance({a, bad}, {b, b}).status == SweepStatus::incompatible_masters, "degree mismatch");
    const Outline empty;
    check(sweep_clearance({empty, empty}, {a, a}).status == SweepStatus::empty, "empty pair");
    check(!sweep_clearance({a, a}, {b, b}, {-1}).certificate &&
              !sweep_clearance({a, a}, {b, b}, {0, 97}).certificate,
          "bad sweep options");
    ComparisonLimits limits;
    limits.max_certificate_pieces = 15;
    check(sweep_clearance({a, a}, {b, b}, {}, limits).status == SweepStatus::limit, "partial root coverage");
    limits = {};
    limits.max_work = 1;
    check(sweep_clearance({a, a}, {b, b}, {}, limits).status == SweepStatus::limit, "ignored work limit");
    std::stop_source stop;
    stop.request_stop();
    check(sweep_clearance({a, b}, {a, b}, {}, {}, stop.get_token()).status == SweepStatus::cancelled,
          "ignored stop");
#ifdef GLYPHOMETRY_TEST_VERIFY
    const auto proof = checked({a, a}, {b, b});
    const auto reject = [&](auto change) {
        auto altered = proof;
        change(altered);
        check(!verification::verify_sweep({a, a}, {b, b}, altered).accepted, "accepted altered proof");
    };
    reject([](auto &c) { c.partition.pop_back(); });
    reject([](auto &c) { c.partition.push_back({}); });
    reject([](auto &c) { c.partition[0].first = 255; });
    reject([](auto &c) { c.distance2.lower += 1; });
    reject([](auto &c) { c.distance2.upper += 1; });
    reject([](auto &c) { c.witness.point_right.x += 1; });
    reject([](auto &c) { c.witness.left.segment = 99; });
    reject([](auto &c) { c.witness.axis = -1; });
    reject([](auto &c) { c.partition.assign(98, {SweepStep::split_left, 0, 0}); });
    check(!verification::verify_sweep({a, b}, {b, b}, proof).accepted, "wrong master binding");
    check(!verification::verify_sweep({a, a}, {b, b}, proof, {}, stop.get_token()).accepted,
          "ignored replay stop");
#endif
}

void natural(const char *file) {
    Font font(file);
    const auto glyph = font.outline(font.mappings().at({0xd6}));
    auto body = glyph, dot = glyph;
    body.contours.resize(2);
    dot.contours = {glyph.contours.at(3)};
    const auto other = transformed(dot, {1, 0, 0, 1, 391, 0});
    const auto sweep = checked({body, body}, {dot, other});
    const auto endpoint = checked({body, body}, {dot, dot});
    check(endpoint.compare(147) == SweepDecision::clear &&
              sweep.distance2 == MeasureInterval{147 * 147, 147 * 147},
          "DejaVu dot clearance");
    std::cout << "DejaVu Sans U+00D6, translated dot, minimum " << sweep.distance().lower << ", witness axis "
              << sweep.witness.axis << ", proof nodes " << sweep.partition.size() << '\n';
}
} // namespace

int main(int argc, char **argv) {
    check(argc == 2, "expected a font fixture");
    hidden_contact();
    curves();
    translations();
    moving_cubics();
    failures();
    natural(argv[1]);
}
