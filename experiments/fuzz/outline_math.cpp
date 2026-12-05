#include <glyphometry/glyph_math.hpp>
#include <glyphometry/measure.hpp>

#include <cstddef>
#include <cstdint>
#include <stdexcept>

// Builds one or two closed contours of small integer controls from the input
// and runs the outline functions on them. Any exception other than a rejected
// input is a finding, as is a crash or a sanitizer report.
namespace {

using namespace glyphometry;

struct Reader {
    const std::uint8_t *data;
    std::size_t size, at = 0;
    bool more() const { return at < size; }
    int next() { return more() ? static_cast<int>(data[at++] % 33) - 16 : 0; }
};

Contour contour(Reader &r, std::size_t segments) {
    Contour c;
    Point start{r.next(), r.next()}, at = start;
    for (std::size_t i = 0; i < segments; ++i) {
        Segment s{at};
        const std::size_t degree = 1 + static_cast<std::size_t>(r.next() + 16) % 3;
        for (std::size_t k = 1; k < degree; ++k)
            s.push_back({r.next(), r.next()});
        at = i + 1 == segments ? start : Point{r.next(), r.next()};
        s.push_back(at);
        c.push_back(s);
    }
    return c;
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size) {
    if (size < 8 || size > 512)
        return 0;
    Reader r{data, size};
    const std::size_t n = 2 + data[0] % 5, m = 2 + data[1] % 5;
    r.at = 2;
    Outline a, b;
    a.contours.push_back(contour(r, n));
    b.contours.push_back(contour(r, m));
    try {
        (void)bounds(a);
        (void)fill_moments(a, 8);
        (void)crossings(a, Rational(r.next()));
        (void)nearest(a, Point{r.next(), r.next()});
        for (const auto &s : a.contours[0])
            for (const auto &t : b.contours[0])
                (void)intersections(s, t);
        (void)to_smooth_quadratics(a.contours[0], Rational(1, 64));
        (void)compatibility(a, b);
        for (const auto &s : a.contours[0]) {
            const auto d = self_intersection(s, Rational(1, 1 << 16));
            if (d.exact && d.kind == SelfIntersection::Kind::loop && evaluate(s, d.s[0]) != evaluate(s, d.u[0]))
                __builtin_trap(); // an exact loop must close
        }
        if (compatibility(a, b).compatible) {
            (void)match_masters(a, b);
            (void)interpolation_hazards(a, b);
        }
        (void)combine(a, b, static_cast<BooleanOp>(data[2] % 4));
    } catch (const std::invalid_argument &) {
        // degenerate segments are rejected by design
    }
    return 0;
}
