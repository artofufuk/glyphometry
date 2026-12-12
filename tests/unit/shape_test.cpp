#include <glyphometry/glyph_math.hpp>
#include <glyphometry/shape.hpp>
#ifdef GLYPHOMETRY_TEST_VERIFY
#include <glyphometry/shape_verifier.hpp>
#endif

#include <algorithm>
#include <array>
#include <random>
#include <stdexcept>
#include <thread>

namespace {
using namespace glyphometry;

void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

Contour polygon(const std::vector<Point> &points) {
    Contour path;
    for (std::size_t i = 0; i < points.size(); ++i)
        path.push_back({points[i], points[(i + 1) % points.size()]});
    return path;
}

Outline shape(Contour path) {
    Outline result;
    result.contours.push_back(std::move(path));
    return result;
}

Outline square() {
    return shape(polygon({{0, 0}, {5, 0}, {5, 5}, {0, 5}}));
}

ShapeKey key(const Outline &o) {
    const auto fingerprint = shape_key(o);
    check(fingerprint.key && fingerprint.status == ShapeStatus::complete, "missing shape key");
    check(fingerprint.key->sha256.size() == 64, "wrong digest length");
    return *fingerprint.key;
}

void equivalent(const Outline &a, const Outline &b, const Affine &map, std::size_t count = 1) {
    const auto ak = key(a), bk = key(b);
    check(ak.sha256 == bk.sha256 && ak.symmetries == count && bk.symmetries == count, "unstable canonical form");
    const auto result = match_shapes(a, b);
    check(result.status == ShapeStatus::complete && result.matches.size() == count, "incomplete map recovery");
    bool found = false;
    std::vector<Affine> seen;
    for (const auto &m : result.matches) {
        check(std::find(seen.begin(), seen.end(), m.transform) == seen.end(), "duplicate map");
        seen.push_back(m.transform);
        found |= m.transform == map;
#ifdef GLYPHOMETRY_TEST_VERIFY
        check(verification::verify_shape(a, b, m).accepted, "independent map replay failed");
#endif
    }
    check(found, "expected map not recovered");
}

void distinct(const Outline &a, const Outline &b) {
    check(key(a).sha256 != key(b).sha256, "distinct path key collision");
    const auto result = match_shapes(a, b);
    check(result.status == ShapeStatus::complete && result.matches.empty(), "false positive");
}

void permutations() {
    const Affine shear{2, 0, Rational(3, 5), -1, -17, 9};
    const auto box = square();
    equivalent(box, transformed(box, shear), shear, 8);
    const auto triangle = shape(polygon({{-1, 7}, {2, 1}, {8, 3}}));
    equivalent(triangle, transformed(triangle, shear), shear, 6);
    distinct(box, shape(polygon({{0, 0}, {5, 5}, {0, 5}, {5, 0}})));
    auto ring = box;
    ring.contours.push_back(reversed(polygon({{1, 1}, {3, 1}, {2, 3}})));
    auto copy = ring;
    std::reverse(copy.contours.begin(), copy.contours.end());
    equivalent(ring, reversed(copy), {});
    copy.contours.front() = reversed(copy.contours.front());
    distinct(ring, copy);
    copy = ring;
    copy.contours[0][0].back().x += Rational(1, boost::multiprecision::cpp_int(1) << 85);
    copy.contours[0][1].front() = copy.contours[0][0].back();
    distinct(ring, copy);
}

Outline test_curve(const Segment &s) {
    return shape({s, {s.back(), {17, 19}}, {{17, 19}, {-7, 6}}, {{-7, 6}, s.front()}});
}

void knots() {
    // The first two cubics have a stationary knot of order two or three.
    const std::vector<std::pair<Segment, Rational>> cases{
        {{{-1, 1}, {1, Rational(-1, 3)}, {-1, Rational(-1, 3)}, {1, 1}}, Rational(1, 2)},
        {{{-8, 0}, {20, 0}, {-50, 0}, {125, 0}}, Rational(2, 7)},
        {{{-4, 0}, {6, 21}, {18, 0}}, Rational(3, 11)},
        {{{-1, -2}, {-5, 8}, {9, 4}, {6, -3}}, Rational(5, 13)}};
    for (const auto &[curve, t] : cases) {
        auto original = test_curve(curve);
        auto pieces = original;
        const auto [a, b] = split(curve, t);
        auto &c = pieces.contours.front();
        c.front() = b.size() < 4 ? elevate(b) : b;
        c.push_back(a);
        equivalent(original, pieces, {});
    }
    // Coincident tangents alone do not justify knot removal.
    auto joint = shape({{{0, 0}, {1, 1}, {2, 0}}, {{2, 0}, {3, -1}, {4, 5}}, {{4, 5}, {0, 0}}});
    check(key(joint).primitives == 3, "distinct polynomial across a smooth joint");
}

// An independent finite oracle. The first three vertices are a fixed
// affine basis. A bijection between four corners must send them to three
// consecutive target vertices in either direction, leaving just one check.
void enumerate_quadrilaterals() {
    std::vector<Point> corners;
    for (int x = -3; x <= 3; ++x)
        for (int y = -3; y <= 3; ++y)
            if (x && y && x + y != 1)
                corners.push_back({x, y}); // No three vertices on a line.

    check(corners.size() == 32, "quadrilateral domain changed");
    for (const auto &p : corners) {
        const auto source = shape(polygon({{0, 0}, {1, 0}, {0, 1}, p}));
        const auto digest = key(source).sha256;
        for (const auto &q : corners) {
            const std::vector<Point> points{{0, 0}, {1, 0}, {0, 1}, q};
            std::vector<Affine> expected;
            for (std::size_t i = 0; i < 4; ++i) {
                for (const std::size_t step : {1, 3}) {
                    const auto &a = points[i];
                    const auto &b = points[(i + step) % 4];
                    const auto &c = points[(i + 2 * step) % 4];
                    const auto &d = points[(i + 3 * step) % 4];
                    const Rational w = 1 - p.x - p.y;
                    if (d.x == w * a.x + p.x * b.x + p.y * c.x && d.y == w * a.y + p.x * b.y + p.y * c.y)
                        expected.push_back({b.x - a.x, b.y - a.y, c.x - a.x, c.y - a.y, a.x, a.y});
                }
            }
            const auto target = shape(polygon(points));
            check((key(target).sha256 == digest) == !expected.empty(), "quadrilateral index mismatch");
            const auto result = match_shapes(source, target);
            check(result.status == ShapeStatus::complete, "unresolved quadrilateral");
            for (const auto &hit : result.matches) {
                const auto it = std::find(expected.begin(), expected.end(), hit.transform);
                check(it != expected.end(), "unexpected or duplicate quadrilateral map");
                expected.erase(it);
            }
            check(expected.empty(), "missed quadrilateral map");
        }
    }
}

void random_maps() {
    const auto original = test_curve({{0, 0}, {4, 17}, {11, 1}, {16, -3}});
    std::mt19937 rng(0x4a7d);
    auto fraction = [&]() { return Rational(static_cast<int>(rng() % 37) - 18, 1 + rng() % 13); };
    for (unsigned i = 0; i < 96; ++i) {
        Affine map;
        do {
            map = {fraction(), fraction(), fraction(), fraction(), fraction(), fraction()};
        } while (map.xx * map.yy == map.xy * map.yx);
        auto converted = transformed(original, map);
        auto &path = converted.contours.front();
        const auto [left, right] = split(path[0], Rational(1 + rng() % 18, 19));
        const auto [one, two] = split(right, Rational(1 + rng() % 16, 17));
        path[0] = two;
        path[1] = elevate(elevate(path[1]));
        path.push_back(left);
        path.push_back(one);
        std::rotate(path.begin(), path.begin() + rng() % path.size(), path.end());
        if (i % 2)
            converted = reversed(converted);
        equivalent(original, rescale_upem(converted, 2048), map);
    }
}

void failures() {
    Outline empty;
    check(shape_key(empty).status == ShapeStatus::empty, "empty key");
    const auto rank_one = shape(polygon({{0, 0}, {1, 0}, {2, 0}}));
    check(shape_key(rank_one).status == ShapeStatus::collinear, "rank one key");
    auto bad = square();
    bad.contours.front().pop_back();
    check(shape_key(bad).status == ShapeStatus::invalid_input, "open contour accepted");
    auto other = square();
    other.frame = "canvas";
    check(match_shapes(square(), other).status == ShapeStatus::incompatible_frame, "frame mismatch");
    ComparisonLimits limits;
    limits.max_certificate_pieces = 31;
    auto short_result = match_shapes(square(), square(), limits);
    check(short_result.status == ShapeStatus::limit && short_result.matches.empty(),
          "partial symmetry list leaked");
    limits = {};
    limits.max_work = 4;
    check(shape_key(square(), limits).status == ShapeStatus::limit, "work limit");
    limits = {};
    limits.max_coordinate_bits = 1;
    check(shape_key(square(), limits).status == ShapeStatus::limit, "coordinate limit");
    std::stop_source source;
    source.request_stop();
    check(match_shapes(square(), square(), {}, source.get_token()).status == ShapeStatus::cancelled, "cancelled");
#ifdef GLYPHOMETRY_TEST_VERIFY
    auto a = square();
    const auto result = match_shapes(a, a);
    check(result.matches.front().transform == Affine{}, "identity preference");
    auto mutated = result.matches.front();
    mutated.transform.dx = 1;
    check(!verification::verify_shape(a, a, mutated).accepted, "altered affine");
    mutated = result.matches.front();
    mutated.proof.contours[0].pieces[0].left.end = Rational(3, 4);
    check(!verification::verify_shape(a, a, mutated).accepted, "altered segment restriction");
    mutated.transform.xx = 0;
    check(!verification::verify_shape(a, a, mutated).accepted, "singular affine");
#endif
}

void fonts(const char *path, const char *changed) {
    const Font face(path), next(changed);
    const auto glyph = [&](std::uint32_t scalar) { return face.outline(face.mappings().at({scalar})); };
    const auto a = glyph(0x41);
    check(key(a).sha256.starts_with("553eafe3deb0"), "v1 shape key drift");
    equivalent(a, glyph(0x2200), {1, 0, 0, -1, 0, 1493});
    equivalent(a, glyph(0x2c6f), {-1, 0, 0, -1, 1400, 1493});
    equivalent(glyph(0x27a1), glyph(0x2b06), {0, 1, -1, 0, 1500, -117}, 2);
    equivalent(glyph(0x20ba), next.outline(next.mappings().at({0x20ba})), {1, 0, 0, 1, 0, -5});
    distinct(a, glyph(0x42));
    std::stop_source source;
    source.request_stop();
    check(!index_shapes(face, {}, source.get_token()), "partial index after cancellation");
    std::array<std::string, 4> digests;
    std::vector<std::jthread> pool;
    for (auto &digest : digests)
        pool.emplace_back([&a, &digest] { digest = key(a).sha256; });
    pool.clear();
    for (const auto &s : digests)
        check(s == digests.front(), "concurrent shape keys");
}

} // namespace

int main(int argc, char **argv) {
    check(argc == 3, "expected two fonts");
    permutations();
    knots();
    enumerate_quadrilaterals();
    random_maps();
    failures();
    fonts(argv[1], argv[2]);
}
