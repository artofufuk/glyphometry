// Run each implementation in its own process so that peak RSS includes
// exactly one workload. Both measure the same 16385 rounded drawings.
#include <glyphometry/deviation.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string_view>
#if defined(__APPLE__) || defined(__linux__)
#include <sys/resource.h>
#endif

namespace {
using namespace glyphometry;

DeviationResult measure(const VariableGlyph &glyph, bool stream) {
#ifndef GLYPHOMETRY_BASELINE
    if (stream)
        return lattice_deviation(FixedGlyph(glyph), {0, 0, 16384, {}, 1});
#else
    if (stream)
        throw std::invalid_argument("baseline only supports sampled");
#endif
    DeviationOptions q;
    q.threshold = 1;
    q.ranges = {{0, 0, 1}};
    q.max_vertices = 16385;
    std::vector<AxisSample> points;
    points.reserve(16383);
    for (int k = 1; k < 16384; ++k)
        points.push_back({0, Rational(k, 16384)});
    return sampled_deviation(glyph, q, {OutlinePrecision::fixed_26_6}, points, {.max_work = 100'000'000});
}

long peak_kib() {
#if defined(__APPLE__) || defined(__linux__)
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
#ifdef __APPLE__
        return usage.ru_maxrss / 1024;
#else
        return usage.ru_maxrss;
#endif
    }
#endif
    return -1;
}
} // namespace

int main(int argc, char **argv) try {
    if (argc != 3)
        throw std::invalid_argument("expected Raleway.ttf sampled|lattice");
    const std::string_view mode(argv[2]);
    if (mode != "sampled" && mode != "lattice")
        throw std::invalid_argument("unknown query");
    const VariableFont font(argv[1]);
    if (font.font().sha256() != "8bbcc3eb8275c388f4bcd998832f8a4b943eadbaf6a595205312774b5951aefb")
        throw std::invalid_argument("expected the repository Raleway fixture");
    const auto glyph = font.glyph(662);
    using Clock = std::chrono::steady_clock;
    std::array<long long, 5> times{};
    std::cout << "mode=" << mode << " gid=" << glyph.glyph_id() << " us=";
    for (auto &us : times) {
        const auto start = Clock::now();
        const auto result = measure(glyph, mode == "lattice");
        us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
        const auto &r = result.report.value();
        if (r.vertices != 16385 || r.relation != DeviationRelation::above ||
            r.peak_squared.lower != Rational(270182149, 268435456) || r.peak_squared.lower != r.peak_squared.upper ||
            r.control_squared != r.peak_squared.lower || !r.location ||
            r.location->normalized.at(0) != Rational(6555, 16384))
            throw std::runtime_error("unexpected peak");
        if (&us == &times.front())
            std::cout << us;
        else
            std::cout << ',' << us;
        if (&us == &times.back())
            std::cout << " peak_squared=" << r.peak_squared.lower << " control_squared=" << r.control_squared;
    }
    std::sort(times.begin(), times.end());
    std::cout << " median_us=" << times[times.size() / 2] << " max_rss_kib=" << peak_kib() << '\n';
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
