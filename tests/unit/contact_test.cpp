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

void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

Outline box(int x, int y, int w = 1, int h = 1) {
    const Point a{x, y}, b{x + w, y}, c{x + w, y + h}, d{x, y + h};
    Outline outline;
    outline.contours = {{{a, b}, {b, c}, {c, d}, {d, a}}};
    return outline;
}

Outline path(const Segment &curve) {
    Outline outline;
    outline.contours = {{curve, {curve.back(), curve.front()}}};
    return outline;
}

Outline point(const Rational &x, const Rational &y) {
    Outline outline;
    outline.contours = {{{{x, y}, {x, y}}}};
    return outline;
}

ContactCertificate checked(OutlineMotion a, OutlineMotion b, const Rational &r, ContactOptions options = {}) {
    auto result = first_contact(a, b, r, options);
    if (!result.certificate || result.status != SweepStatus::bounded || !result.target_met) {
        std::cerr << "status " << int(result.status) << " work " << result.stats.work << " leaves "
                  << result.stats.certificate_pieces << '\n';
        if (result.certificate)
            std::cerr << "safe before " << result.certificate->safe_before << '\n';
        throw std::runtime_error("first contact unresolved");
    }
    auto &proof = *result.certificate;
    if (const auto time = proof.first_axis()) {
        require(time->lower >= 0 && time->upper <= 1 && time->lower <= time->upper &&
                    time->upper - time->lower <= options.axis_tolerance,
                "bad first-contact interval");
    } else {
        require(proof.decision == SweepDecision::clear && proof.safe_before == 1 && !proof.witness,
                "unconfirmed clean interval");
    }
#ifdef GLYPHOMETRY_TEST_VERIFY
    const auto replay = verification::verify_contact(a, b, r, proof);
    if (!replay.accepted)
        throw std::runtime_error(replay.reason);
#endif
    return std::move(proof);
}

void known_times() {
    const auto a = box(0, 0), b = box(5, 0), c = box(-3, 0), d = box(1, 0);
    const auto gap = checked({a, a}, {b, c}, 2, {0});
    const auto hit = checked({a, a}, {b, c}, 0, {0});
    require(gap.first_axis() == MeasureInterval{Rational(1, 4), Rational(1, 4)}, "clearance entry");
    require(hit.first_axis() == MeasureInterval{Rational(1, 2), Rational(1, 2)}, "first contact");
    require(checked({c, b}, {a, a}, 0, {0}).safe_before == Rational(1, 4), "reverse traversal");
    require(checked({a, a}, {b, d}, 0, {0}).first_axis() == MeasureInterval{1, 1}, "contact at the last endpoint");
    require(checked({a, a}, {d, b}, 0, {0}).first_axis() == MeasureInterval{0, 0},
            "contact at the first endpoint");
    require(checked({a, b}, {b, box(10, 0)}, 3, {0}).decision == SweepDecision::clear, "unsynchronized motion");
    auto multi = b;
    multi.contours.push_back(box(3, 0).contours.front());
    auto end = c;
    end.contours.push_back(box(-5, 0).contours.front());
    require(checked({a, a}, {multi, end}, 0, {0}).safe_before == Rational(1, 4), "later contour hits first");

    const auto p = box(0, 2), q = box(3, -1);
    require(checked({a, a}, {p, q}, 0, {0}).safe_before == Rational(1, 3), "isolated contact");
    const auto origin = point(0, 0);
    const auto tangent = checked({origin, origin}, {point(-1, 1), point(2, 1)}, 1, {0});
    require(tangent.first_axis() == MeasureInterval{Rational(1, 3), Rational(1, 3)}, "double root");
    const auto low = point(-2, Rational(1, 2)), high = point(2, Rational(1, 2));
    const auto irrational = checked({origin, origin}, {low, high}, 1, {Rational(1, 1LL << 40)});
    const auto time = irrational.first_axis().value();
    auto polynomial = [](const Rational &t) -> Rational { return (4 * t - 2) * (4 * t - 2) - Rational(3, 4); };
    require(time.upper < Rational(1, 2) && polynomial(time.lower) > 0 && polynomial(time.upper) < 0,
            "wrong quadratic root bracket");
}

// Two congruent translating rectangles meet when their relative displacement
// enters [-w,w] x [-h,h]. Intersect the four half-line constraints directly.
std::optional<Rational> slab_time(int x, int y, int vx, int vy, int w, int h) {
    Rational lo = 0, hi = 1;
    auto clip = [&](int p, int v, int width) {
        if (v == 0)
            return -width <= p && p <= width;
        const Rational a = Rational(-width - p) / v, b = Rational(width - p) / v;
        lo = std::max(lo, std::min(a, b));
        hi = std::min(hi, std::max(a, b));
        return lo <= hi;
    };
    if (clip(x, vx, w) && clip(y, vy, h))
        return lo;
    return {};
}

void translations() {
    std::mt19937 rng(4059);
    auto coord = [&]() { return int(rng() % 31) - 15; };
    unsigned count = 0;
    for (int i = 0; i < 256; ++i) {
        const int x = coord(), y = coord(), vx = coord() - x, vy = coord() - y, dx = coord(), dy = coord();
        const int w = 1 + int(rng() % 7), h = 1 + int(rng() % 7);
        const auto expected = slab_time(x, y, vx, vy, w, h);
        // An invertible shear/reflection preserves exactly the set of hit times.
        const Affine map{2, 1, 3, -2, 11, -17};
        const auto a = transformed(box(0, 0, w, h), map), b = transformed(box(dx, dy, w, h), map);
        const auto c = transformed(box(x, y, w, h), map),
                   d = transformed(box(x + vx + dx, y + vy + dy, w, h), map);
        const auto proof = checked({a, b}, {c, d}, 0, {0, 0});
        if (expected) {
            ++count;
            require(proof.first_axis() == MeasureInterval{*expected, *expected}, "wrong entry time");
        } else
            require(proof.decision == SweepDecision::clear, "false contact");
    }
    std::cout << "256 affine rectangle motions, " << count << " hits, " << 256 - count << " clear\n";
}

void curved() {
    // The quadratic is y=1+(3u-1)^2. During descent its minimum over the
    // horizontal baseline reaches clearance 1/2 exactly at t=1/4.
    const auto base = path({{-2, 0}, {3, 0}});
    const Segment arc{{-1, 2}, {Rational(1, 2), -1}, {2, 5}};
    for (const auto &curve : {arc, elevate(arc)}) {
        const auto start = path(curve);
        const auto end = transformed(start, {1, 0, 0, 1, 0, -2});
        auto proof = checked({base, base}, {start, end}, Rational(1, 2), {Rational(1, 65536)});
        auto time = proof.first_axis().value();
        require(time.lower <= Rational(1, 4) && time.upper >= Rational(1, 4), "curved entry");
    }
    const auto p = path({{1, 0}, {0, 1}}), q = path({{0, 1}, {-1, 0}}), o = point(0, 0);
    require(checked({p, q}, {o, o}, Rational(49, 100)).decision == SweepDecision::clear, "false rotating contact");
    auto tangent = checked({p, q}, {o, o}, Rational(1, 2), {0});
    require(tangent.first_axis() == MeasureInterval{Rational(1, 2), Rational(1, 2)}, "rotating threshold");
    const auto coarse = first_contact({p, q}, {o, o}, 0, {0, 0});
    require(coarse.certificate && !coarse.target_met && coarse.certificate->decision == SweepDecision::undecided &&
                !coarse.certificate->first_axis(),
            "uncertainty was lost");
#ifdef GLYPHOMETRY_TEST_VERIFY
    require(verification::verify_contact({p, q}, {o, o}, 0, *coarse.certificate).accepted, "prefix rejected");
#endif
}

void failure_cases() {
    const auto a = box(0, 0), b = box(5, 0), c = box(-3, 0);
    require(!first_contact({a, a}, {b, c}, -1).certificate && !first_contact({a, a}, {b, c}, 0, {2}).certificate &&
                !first_contact({a, a}, {b, c}, 0, {0, 97}).certificate,
            "bad options accepted");
    ComparisonLimits limits;
    limits.max_certificate_pieces = 15;
    require(first_contact({a, a}, {b, c}, 0, {}, limits).status == SweepStatus::limit, "partial roots accepted");
    limits = {};
    limits.max_work = 1;
    require(!first_contact({a, a}, {b, c}, 0, {}, limits).certificate, "work budget ignored");
    std::stop_source source;
    source.request_stop();
    require(first_contact({a, a}, {b, c}, 0, {}, {}, source.get_token()).status == SweepStatus::cancelled,
            "stop ignored");
#ifdef GLYPHOMETRY_TEST_VERIFY
    const auto proof = checked({a, a}, {b, c}, 2);
    auto reject = [&](auto alter) {
        auto bad = proof;
        alter(bad);
        require(!verification::verify_contact({a, a}, {b, c}, 2, bad).accepted, "altered contact accepted");
    };
    reject([](auto &p) { p.witness.reset(); });
    reject([](auto &p) { p.witness->point_left.x += 1; });
    reject([](auto &p) { p.partition.pop_back(); });
    reject([](auto &p) { p.partition.front() = {SweepStep::split_axis}; });
    reject([](auto &p) { p.partition.front() = {SweepStep::perpendicular, 2, 0}; });
    reject([](auto &p) {
        p.decision = SweepDecision::clear;
        p.witness.reset();
        p.safe_before = 1;
    });
    reject([](auto &p) {
        p.safe_before = Rational(3, 8);
        p.witness->axis = Rational(3, 8);
        p.witness->point_right.x -= 1;
    });
    require(!verification::verify_contact({a, a}, {b, c}, 1, proof).accepted, "changed radius");
    require(!verification::verify_contact({a, a}, {c, b}, 2, proof).accepted, "changed endpoints");
#endif
}

// Independent fixture check. Use the upper-left arc's explicit polynomial
// and a supporting tangent, without the contact search or its replay code.
void check_crest(const Outline &body, const Outline &dot, const MeasureInterval &time) {
    const auto &arc = body.contours.at(1).at(7);
    require(arc == Segment{{Rational(607, 2), Rational(2619, 2)}, {492, 1520}, {807, 1520}},
            "unexpected cap geometry");
    const auto &corner = dot.contours.at(0).at(1).back();
    require(corner == Point{713, 1667}, "unexpected mark corner");
    auto curve = [](const Rational &u) -> Point {
        return {807 - 630 * u + Rational(253, 2) * u * u, 1520 - Rational(421, 2) * u * u};
    };
    auto tangent = [](const Rational &u) -> Point { return {-630 + 253 * u, -421 * u}; };
    auto project = [](const Point &p, const Point &q) -> Rational { return p.x * q.x + p.y * q.y; };
    // Bisection only selects a candidate. The exact inequalities below
    // establish the result whether or not that candidate is a minimizer.
    auto foot = [&](const Point &c) {
        Rational l = 0, h = Rational(1, 4);
        for (unsigned k = 0; k < 64; ++k) {
            const Rational u = (l + h) / 2;
            const auto q = curve(u);
            if (project({q.x - c.x, q.y - c.y}, tangent(u)) < 0)
                l = u;
            else
                h = u;
        }
        return l;
    };
    const Point before{corner.x + 391 * time.lower, corner.y};
    const auto u = foot(before);
    const auto dir = tangent(u);
    const Point n{dir.y, -dir.x};
    const Rational cap = project(curve(u), n);
    // The projection of this arc has zero derivative and negative
    // second derivative at u. All other controls lie below its tangent.
    require(n.x < 0 && n.y > 0 && project({253, -421}, n) < 0, "wrong support direction");
    for (const auto &contour : body.contours)
        for (const auto &s : contour)
            if (&s != &arc)
                for (const auto &p : s)
                    require(project(p, n) <= cap, "cap is not supporting");
    for (const auto &s : dot.contours.front())
        for (const auto &p : s)
            require(project(p, n) >= project(corner, n), "wrong mark extremum");
    const Rational gap = project(before, n) - cap;
    require(gap > 0 && gap * gap > 150 * 150 * project(n, n), "too late for a clear prefix");
    const Point after{corner.x + 391 * time.upper, corner.y};
    const auto p = curve(foot(after));
    const Point delta{after.x - p.x, after.y - p.y};
    require(project(delta, delta) <= 150 * 150, "unattained upper bound");
}

void natural(const char *file) {
    const Font font(file);
    const auto glyph = font.outline(font.mappings().at({0xd6}));
    auto body = glyph, dot = glyph;
    body.contours.resize(2);
    dot.contours = {glyph.contours.at(3)};
    const auto other = transformed(dot, {1, 0, 0, 1, 391, 0});
    const auto approach = checked({body, body}, {dot, other}, 150, {Rational(1, 1LL << 32)});
    const auto time = approach.first_axis().value();
    require(time.lower > 0 && time.upper < Rational(1, 2), "DejaVu approach");
    require(checked({body, body}, {dot, other}, 146).decision == SweepDecision::clear, "DejaVu clear");
    check_crest(body, dot, time);
    std::cout.precision(15);
    std::cout << "DejaVu Sans U+00D6, 150-unit entry [" << time.lower.convert_to<double>() << ", "
              << time.upper.convert_to<double>() << "], " << approach.partition.size() << " proof nodes\n";
}

} // namespace

int main(int argc, char **argv) {
    require(argc == 2, "expected font fixture");
    known_times();
    translations();
    curved();
    failure_cases();
    natural(argv[1]);
}
