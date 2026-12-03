#include "measure_fixtures.hpp"
#include <iostream>

namespace {
using namespace measure_examples;

void boolean_rectangles() {
    auto a = shape({rect(-2, -2, 0, 2)}), b = shape({rect(-1, -2, 2, 2)});
    auto m = run(a, b);
    std::array<int, 7> area{8, 12, 16, 4, 8, 4, 12}, mx{-8, 6, 0, -2, 8, -6, 2};
    for (std::size_t i = 0; i < 7; ++i) {
        const auto &r = m.regions[i];
        exact(r.area, area[i]);
        exact(r.moment_x, mx[i]);
        exact(r.moment_y, 0);
        exact(r.centroid_x.value(), Rational(mx[i]) / area[i]);
        exact(r.centroid_y.value(), 0);
    }
    auto reflected = shape({rect(-3, 1, -1, 5)});
    const auto shifted = run(reflected).regions[0];
    exact(shifted.area, 8);
    exact(shifted.moment_x, -16);
    exact(shifted.moment_y, 24);
    // Reflect x and translate y by +3 on the left input.
    auto transformed = a;
    for (auto &c : transformed.contours)
        for (auto &s : c)
            for (auto &p : s) {
                p.x = -p.x;
                p.y += 3;
            }
    auto r = run(transformed).regions[0];
    exact(r.moment_x, 8);
    exact(r.moment_y, 24);
}

void winding_cases() {
    auto ring = shape({rect(0, 0, 4, 4), rect(1, 3, 3, 1)});
    auto doubled = shape({rect(0, 0, 4, 4), rect(0, 0, 4, 4)});
    auto cancelled = shape({rect(0, 0, 4, 4), rect(0, 4, 4, 0)});
    exact(run(ring).regions[0].area, 12);
    exact(run(doubled).regions[0].area, 16);
    auto empty = run(cancelled).regions[0];
    exact(empty.area, 0);
    require(!empty.centroid_x, "centroid for empty region");
    auto reverse = shape({rect(0, 4, 4, 0)});
    auto bools = run(doubled, reverse);
    exact(bools.regions[2].area, 16);
    exact(bools.regions[6].area, 0);
    auto bow = shape({polygon({{0, 0}, {4, 4}, {0, 4}, {4, 0}})});
    auto bow_result = run(bow).regions[0];
    contains(bow_result.area, 8);
    contains(bow_result.moment_x, 16);
    contains(bow_result.moment_y, 16);
    require(bow_result.area.lower > 0 && bow_result.area.upper < 16, "self-crossing bound width");
    auto tiny = shape({rect(0, 0, 1, 1),
                       rect(Rational(1) / 256, Rational(2) / 256, Rational(2) / 256, Rational(1) / 256),
                       rect(2, 0, Rational(513) / 256, Rational(1) / 256),
                       {{{3, 0}, {3, 0}}}});
    contains(run(tiny).regions[0].area, 1);
    auto slit = shape({rect(0, 0, 1, 1), rect(Rational(257) / 256, 0, 2, 1)});
    contains(run(slit).regions[0].area, Rational(511) / 256);
    auto first = shape({rect(0, 0, 2, 2)}), second = shape({rect(0, 0, 4, 1)});
    auto same_area = run(first, second);
    exact(same_area.regions[0].area, 4);
    exact(same_area.regions[1].area, 4);
    exact(same_area.regions[6].area, 4);
}

void curves_and_limits() {
    auto q = shape({{{{0, 0}, {1, 2}, {2, 0}}, {{2, 0}, {0, 0}}}});
    MeasureLimits limits;
    limits.curve_depth = 3;
    limits.max_depth = 0;
    auto previous = run(q, {}, limits).regions[0];
    require(!previous.centroid_x, "unbounded centroid with zero lower area");
    for (unsigned i = 1; i <= 5; ++i) {
        limits.max_depth = i;
        auto next = run(q, {}, limits).regions[0];
        contains(next.area, Rational(4) / 3);
        contains(next.moment_x, Rational(4) / 3);
        contains(next.moment_y, Rational(8) / 15);
        require(next.area.lower >= previous.area.lower && next.area.upper <= previous.area.upper,
                "refinement");
        if (next.centroid_x) {
            contains(*next.centroid_x, 1);
            contains(*next.centroid_y, Rational(2) / 5);
        }
        previous = std::move(next);
    }
    auto cubic = shape({{{{0, 0}, {1, 1}, {2, 1}, {3, 0}}, {{3, 0}, {0, 0}}}});
    auto c = run(cubic, {}, limits).regions[0];
    contains(c.area, Rational(3) / 2);
    contains(c.moment_x, Rational(9) / 4);
    contains(c.moment_y, Rational(9) / 20);
    limits.max_cells = 5;
    auto capped = measure_regions(q, cubic, limits);
    require(capped.certificate && capped.cells <= 5 && capped.stop == MeasureStop::cell_limit,
            "cell budget");
    contains(capped.certificate->regions[0].area, Rational(4) / 3);
    limits.max_work = 0;
    auto no_work = measure_regions(q, cubic, limits);
    require(no_work.certificate && no_work.work == 0 && no_work.stop == MeasureStop::work_limit,
            "work budget");
    contains(no_work.certificate->regions[0].area, Rational(4) / 3);
    limits.max_segments = 1;
    require(measure_regions(q, {}, limits).stop == MeasureStop::segment_limit, "segment budget");
    std::stop_source stop;
    stop.request_stop();
    require(measure_regions(q, {}, limits, stop.get_token()).status == MeasureStatus::cancelled,
            "cancellation");
    auto invalid = q;
    invalid.contours[0][1].back().x = 1;
    require(measure_regions(invalid, {}).status == MeasureStatus::invalid_input, "open contour");
    auto wrong = q;
    wrong.units_per_em = 500;
    require(measure_regions(wrong, q).status == MeasureStatus::unsupported, "mixed UPM");
    auto huge = q;
    huge.contours[0][0][1].x = boost::multiprecision::cpp_int(1) << 130;
    require(measure_regions(huge, {}).stop == MeasureStop::coordinate_bits, "bit budget");
    auto empties = run({}, {});
    for (const auto &r : empties.regions) {
        exact(r.area, 0);
        require(!r.centroid_y, "empty pair centroid");
    }
}
} // namespace

int main() {
    try {
        boolean_rectangles();
        winding_cases();
        curves_and_limits();
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
