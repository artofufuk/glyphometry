#include <glyphometry/c_api.h>
#include <glyphometry/fast_math.hpp>
#include <glyphometry/glyph_math.hpp>

#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace {
using namespace glyphometry;
int failures = 0;

void check(bool condition, const char *name) {
    if (!condition) {
        std::fprintf(stderr, "failed: %s\n", name);
        ++failures;
    }
}

void check_winding() {
    Outline cap;
    cap.contours = {{{{0, 0}, {1, 2}, {2, 0}}, {{2, 0}, {0, 0}}}};
    const Rational x(1, 3), y = x * (2 - x);
    const Rational delta(1, boost::multiprecision::cpp_int(1) << 160);
    check(winding_at(cap, {x, y - delta}) == -1, "point immediately inside quadratic");
    check(winding_at(cap, {x, y + delta}) == 0, "point immediately outside quadratic");
    check(!winding_at(cap, {x, y}), "point on quadratic");
    const FastOutline fast(cap);
    check(fast.contains(0.25, std::nextafter(0.4375, 0.0)), "one ulp inside quadratic");
    check(!fast.contains(0.25, 0.4375), "exact point on quadratic");
    Outline many;
    many.contours.assign(2100, {{{0, 0}, {1, 0}}, {{1, 0}, {1, 1}}, {{1, 1}, {0, 1}}, {{0, 1}, {0, 0}}});
    check(winding_at(many, {Rational(1, 2), Rational(1, 2)}) == 2100, "large winding");
}

void check_abi(const char *path) {
    gm_font_t *font = gm_font_open(path);
    check(font != nullptr, "font open");
    gm_outline_t *wrong = gm_font_outline(font, 65536u + 152);
    check(!wrong && *gm_last_error(), "out-of-range gid must not wrap");
    gm_outline_free(wrong);
    gm_font_free(font);

    gm_outline_t *outline = gm_outline_new(1000);
    gm_outline_move_to(outline, 0, 0);
    gm_outline_line_to(outline, 1, 0);
    auto *clone = gm_outline_clone(outline);
    check(clone && gm_outline_line_to(clone, 0, 1) && gm_outline_close(clone) &&
              gm_outline_contour_count(clone) == 1 && gm_outline_contour_count(outline) == 0,
          "clone preserves the builder without sharing mutable state");
    gm_outline_free(clone);
    gm_outline_line_to(outline, 1, 1);
    gm_outline_close(outline);
    gm_path_sink_t sink{};
    sink.move_to = [](double, double, void *) { throw 7; };
    try {
        check(!gm_outline_visit(outline, &sink, nullptr) && *gm_last_error(), "visitor diagnostic");
    } catch (...) {
        check(false, "exception crossed the C boundary");
    }
    double lo = 0, hi = 0;
    check(gm_outline_perimeter(outline, 0.01, &lo, &hi) && (Rational(lo) - 2) * (Rational(lo) - 2) < 2 &&
              (Rational(hi) - 2) * (Rational(hi) - 2) > 2,
          "binary64 perimeter encloses 2 + sqrt(2)");
    gm_outline_free(outline);
}

void check_inverse_length() {
    // x = 3t - t^3, y = 3t^2, so speed is 3(1 + t^2).
    const Segment curve{{0, 0}, {1, 0}, {2, 1}, {2, 3}};
    const auto distance = [](const Rational &t) -> Rational { return 3 * t + t * t * t; };
    const Rational tol(1, 2048);
    for (const Rational &s : {Rational(13, 8), Rational(13, 8) + Rational(1, 100000000),
                              Rational(13, 8) - Rational(1, 100000000), Rational(28, 27)}) {
        const auto t = parameter_at_arc_length(curve, s, tol);
        check(t && (*t)[1] - (*t)[0] <= tol && distance((*t)[0]) <= s && s <= distance((*t)[1]),
              "inverse arc length must bracket analytic solution");
    }
    const Segment diagonal{{0, 0}, {1, 1}};
    const Rational tiny(1, boost::multiprecision::cpp_int(1) << 120);
    const auto t = parameter_at_arc_length(diagonal, 1, tiny);
    check(t && (*t)[1] - (*t)[0] <= tiny && 2 * (*t)[0] * (*t)[0] < 1 && 2 * (*t)[1] * (*t)[1] > 1,
          "narrow diagonal inverse");
}

void check_overlap() {
    Outline duplicate;
    duplicate.contours.assign(2, {{{0, 0}, {2, 0}}, {{2, 0}, {2, 1}}, {{2, 1}, {0, 1}}, {{0, 1}, {0, 0}}});
    const auto m = overlap_metrics(duplicate, Outline{});
    check(!m || (m->area_a == 2 && m->iou == 0), "unresolved fill must not be reported as empty");
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    check_winding();
    check_abi(argv[1]);
    check_overlap();
    check_inverse_length();
    return failures != 0;
}
