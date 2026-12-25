#include <glyphometry/ink_verifier.hpp>

#include <algorithm>
#include <array>
#include <random>
#include <stdexcept>

namespace {
using namespace glyphometry;

void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

InkCertificate measure(const Outline &a, const Outline &b, const InkOptions &options = {}) {
    const auto result = compare_ink(a, b, options);
    require(result.certificate && result.target_met, "unresolved property case");
    require(verification::verify_ink(a, b, *result.certificate, options.window).accepted, "property replay");
    return *result.certificate;
}

// Unit cells are an independent oracle on the integer grid. The affine
// images include shear and reflection, and preserve all winding cancellations.
void overlays(std::mt19937 &rng) {
    for (unsigned trial = 0; trial < 128; ++trial) {
        std::array<Outline, 2> outlines;
        int cells[2][8][8]{};
        for (int side = 0; side < 2; ++side)
            for (int j = 0; j < 4; ++j) {
                const int x = rng() % 7, y = rng() % 7;
                const int r = x + 1 + static_cast<int>(rng() % (8 - x)),
                          t = y + 1 + static_cast<int>(rng() % (8 - y));
                const bool reverse = rng() % 2;
                std::array<Point, 4> corners{{{x, y}, {r, y}, {r, t}, {x, t}}};
                if (reverse)
                    std::reverse(corners.begin(), corners.end());
                Contour box;
                for (unsigned i = 0; i < 4; ++i)
                    box.push_back({corners[i], corners[(i + 1) % 4]});
                outlines[side].contours.push_back(std::move(box));
                for (int u = x; u < r; ++u)
                    for (int v = y; v < t; ++v)
                        cells[side][u][v] += reverse ? -1 : 1;
            }
        const bool clip = trial % 2;
        int bins[4]{};
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 8; ++j)
                if (!clip || (i >= 1 && i < 6 && j >= 3 && j < 7))
                    ++bins[(cells[0][i][j] != 0 ? 1 : 0) + (cells[1][i][j] != 0 ? 2 : 0)];
        InkOptions options;
        if (clip) {
            options.window = InkWindow{1, 3, 6, 7};
        } else {
            for (auto &outline : outlines)
                for (auto &contour : outline.contours)
                    for (auto &s : contour)
                        for (auto &p : s)
                            p = {2 * p.x + 3 * p.y + 7, p.x - p.y - 13};
        }
        const auto result = measure(outlines[0], outlines[1], options);
        const int det = clip ? 1 : 5;
        require(result.joint_error == 0 && result.removed == det * bins[1] && result.added == det * bins[2] &&
                    result.shared == det * bins[3],
                "winding cell mismatch");
    }
}

// x=3t. Integrate the two Bernstein terms of y(t) analytically up to
// each rational cut. Some cuts cannot be reached by dyadic subdivision.
void partial_cubics(std::mt19937 &rng) {
    for (unsigned trial = 0; trial < 64; ++trial) {
        const int a = 1 + rng() % 9, b = 1 + rng() % 9;
        const Rational t(1 + rng() % 22, 23);
        const Rational exact = 9 * (a * (t * t / 2 - 2 * t * t * t / 3 + t * t * t * t / 4) +
                                    b * (t * t * t / 3 - t * t * t * t / 4));
        Outline cap;
        cap.contours = {{{{0, 0}, {1, a}, {2, b}, {3, 0}}, {{3, 0}, {0, 0}}}};
        const InkOptions options{InkWindow{0, 0, 3 * t, 12}, Rational(1, 10'000'000)};
        const auto range = measure(cap, {}, options).area(RegionOp::left);
        require(range.lower <= exact && exact <= range.upper &&
                    range.upper - range.lower <= options.max_area_width,
                "clipped cubic misses analytic integral");
    }
}
} // namespace

int main() {
    std::mt19937 rng(0x31f9a8);
    overlays(rng);
    partial_cubics(rng);
}
