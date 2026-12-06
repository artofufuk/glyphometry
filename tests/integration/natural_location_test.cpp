#include <glyphometry/font.hpp>
#include <glyphometry/gaps.hpp>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;

void require(bool condition, const char *why) {
    if (!condition)
        throw std::runtime_error(why);
}

Point quadratic(const Segment &s, const Rational &t) {
    const Rational u = 1 - t;
    return {u * u * s[0].x + 2 * u * t * s[1].x + t * t * s[2].x,
            u * u * s[0].y + 2 * u * t * s[1].y + t * t * s[2].y};
}

// The caller has proved that x increases and y is monotone on this arc.
GapInterval at_x(const Segment &s, const Rational &x) {
    Rational a = 0, b = 1;
    for (unsigned i = 0; i < 64; ++i) {
        const Rational mid = (a + b) / 2;
        if (quadratic(s, mid).x < x)
            a = mid;
        else
            b = mid;
    }
    const auto p = quadratic(s, a), q = quadratic(s, b);
    return {std::min(p.y, q.y), std::max(p.y, q.y)};
}

void check_dot(const Outline &body, const Outline &mark, int x0, int x1, int floor_y, std::size_t cap_index,
               bool rising) {
    const auto &dot = mark.contours.at(0);
    require(dot.size() == 4, "expected rectangular mark");
    bool flat_floor = false;
    for (const auto &s : dot) {
        require(s.size() == 2, "unexpected mark curve");
        for (const auto &p : s)
            require(x0 <= p.x && p.x <= x1 && floor_y <= p.y, "unexpected mark extent");
        if (s.front().y == floor_y && s.back().y == floor_y && std::min(s.front().x, s.back().x) == x0 &&
            std::max(s.front().x, s.back().x) == x1)
            flat_floor = true;
    }
    require(flat_floor, "missing full horizontal lower edge");

    const auto &top = body.contours.at(1).at(cap_index);
    Segment cap = top;
    if (cap.front().x > cap.back().x)
        std::reverse(cap.begin(), cap.end());
    require(cap.size() == 3 && cap[0].x < cap[1].x && cap[1].x < cap[2].x && cap[0].x <= x0 &&
                x1 <= cap[2].x,
            "cap does not cover the mark");
    require(rising ? cap[0].y <= cap[1].y && cap[1].y <= cap[2].y && cap[0].y < cap[2].y
                   : cap[0].y >= cap[1].y && cap[1].y >= cap[2].y && cap[0].y > cap[2].y,
            "expected a strictly monotone cap");
    const Rational min_y = at_x(cap, rising ? x0 : x1).lower;
    for (const auto &contour : body.contours) {
        for (const auto &s : contour) {
            if (&s == &top)
                continue;
            if (std::all_of(s.begin(), s.end(), [&](const Point &p) { return p.x < x0; }) ||
                std::all_of(s.begin(), s.end(), [&](const Point &p) { return p.x > x1; }))
                continue;
            require(std::all_of(s.begin(), s.end(), [&](const Point &p) { return p.y < min_y; }),
                    "another arc could mask the selected top");
        }
    }
    // A flat floor and this strictly monotone upper envelope have one minimizer.
    const Rational minimizer = rising ? x1 : x0;
    const auto y = at_x(cap, minimizer);
    const auto coarse = local_vertical_clearance_location(body, mark);
    const Rational target(1, 100);
    const auto fine = local_vertical_clearance_location(body, mark, {}, target);
    for (const auto *r : {&coarse, &fine}) {
        require(r->clearance.bounds && r->clearance.bounds->lower <= floor_y - y.upper &&
                    r->clearance.bounds->upper >= floor_y - y.lower,
                "clearance missed independent ordinate");
        require(r->possible_x.size() == 1 && r->possible_x.front().lower <= minimizer &&
                    minimizer <= r->possible_x.front().upper,
                "location missed exact extremum");
    }
    const auto &outer = coarse.possible_x.front(), &inner = fine.possible_x.front();
    require(fine.x_tolerance_met == true && outer.lower <= inner.lower && inner.upper <= outer.upper &&
                inner.upper - inner.lower <= target && inner.upper - inner.lower < outer.upper - outer.lower,
            "requested precision did not narrow the cover");
    std::cout << "exact_x=" << minimizer.str() << " visits=" << coarse.clearance.visited << ','
              << fine.clearance.visited << " coarse_x=[" << outer.lower.str() << ',' << outer.upper.str()
              << "] fine_x=[" << inner.lower.str() << ',' << inner.upper.str() << "]\n";
}
} // namespace

int main(int argc, char **argv) try {
    require(argc == 2, "expected a font path");
    Font font{std::filesystem::path(argv[1])};
    require(font.sha256() == "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22",
            "unexpected font");
    const auto gid = font.mappings().at({0xD6});
    require(gid == 152, "unexpected glyph id");
    const auto original = font.outline(gid);
    require(original.contours.size() == 4, "unexpected role partition");
    auto body = original;
    body.contours.resize(2);
    auto left = original, right = original;
    left.contours = {original.contours.at(3)};
    right.contours = {original.contours.at(2)};
    check_dot(body, left, 510, 713, 1667, 7, true);
    check_dot(body, right, 901, 1104, 1667, 0, false);
    for (const auto &offset : {Point{64, 0}, Point{0, 16}}) {
        auto moved = left;
        for (auto &s : moved.contours.front())
            for (auto &p : s) {
                p.x += offset.x;
                p.y += offset.y;
            }
        const int dx = offset.x.convert_to<int>(), dy = offset.y.convert_to<int>();
        check_dot(body, moved, 510 + dx, 713 + dx, 1667 + dy, 7, true);
    }
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
