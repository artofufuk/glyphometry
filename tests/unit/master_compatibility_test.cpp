#include <glyphometry/glyph_math.hpp>

#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace glyphometry;

void check(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

Outline master(unsigned units, int size) {
    Outline o;
    o.frame = "baseline";
    o.units_per_em = units;
    const Point a{0, 0}, b{size, 0}, c{0, size};
    o.contours = {{{a, b}, {b, c}, {c, a}}};
    return o;
}

void reject(const Outline &a, const Outline &b, std::string_view problem) {
    const auto status = compatibility(a, b);
    check(!status.compatible && status.problem.find(problem) != std::string::npos, "missing coordinate diagnostic");
    check(!match_masters(a, b), "matching across coordinate systems");
    check(!interpolate(a, b, 1), "endpoint inherited the wrong coordinate system");
    check(!interpolation_hazards(a, b), "hazards across coordinate systems");
    try {
        (void)unsafe_instances(a, b, 1);
    } catch (const std::invalid_argument &) {
        return;
    }
    throw std::runtime_error("sampling across coordinate systems");
}
} // namespace

int main() {
    const auto a = master(1000, 100);
    auto b = master(2000, 200);
    reject(a, b, "units per em");
    reject(b, a, "units per em");
    b.units_per_em = 0;
    reject(b, b, "units per em");
    b.units_per_em = a.units_per_em;
    b.frame = "cap-height";
    reject(a, b, "frame");
    b.frame.clear();
    reject(b, b, "frame");

    b.frame = a.frame;
    check(compatibility(a, b).compatible && match_masters(a, b), "matching custom frames");
    const auto mid = interpolate(a, b, Rational(1, 2));
    check(mid && mid->units_per_em == a.units_per_em && mid->frame == a.frame &&
              mid->contours == master(1000, 150).contours, "shared frame and scale");
    check(unsafe_instances(a, b, 2).empty(), "safe instances in a custom frame");
    const auto collapsed = master(1000, 0);
    check(unsafe_instances(a, collapsed, 2) == std::vector<Rational>{1}, "sample final endpoint once");
    check(unsafe_instances(collapsed, a, 2) == std::vector<Rational>{0}, "sample initial endpoint once");

    b.contours.front().front().clear();
    check(!compatibility(a, b).compatible && !compatibility(b, b).compatible &&
          !interpolate(b, b, 0) && !interpolation_hazards(b, b), "malformed segment diagnostic");
    try {
        (void)match_masters(a, b);
    } catch (const std::invalid_argument &) {
        return 0;
    }
    throw std::runtime_error("empty segment accepted during matching");
}
