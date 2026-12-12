#include <glyphometry/area.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <utility>

namespace {
using namespace glyphometry;

// An independent integer oracle for the small-coefficient corpus.
// Each half uses four times the restricted Bernstein coefficients.
// Twelve splits starting at {-1,0,1} need at most 25 magnitude bits.
using Net = std::array<int, 9>;

Net half(const Net &net, bool upper, bool vertical) {
    Net result{};
    for (int i = 0; i < 3; ++i) {
        const auto a = static_cast<std::size_t>(vertical ? 3 * i : i);
        const auto b = a + (vertical ? 1u : 3u);
        const auto c = b + (vertical ? 1u : 3u);
        const int center = net[a] + 2 * net[b] + net[c];
        result[a] = upper ? center : 4 * net[a];
        result[b] = 2 * (net[b] + (upper ? net[c] : net[a]));
        result[c] = upper ? 4 * net[c] : center;
    }
    return result;
}

// A squared bilinear form can vanish along a curved arc that no finite
// dyadic partition follows. Test the possible square roots with unit
// corner magnitudes. A sign change of the root proves a zero.
bool square_with_zero(const Net &net) {
    for (int b : {-1, 1})
        for (int c : {-1, 1})
            for (int d : {-1, 1}) {
                const Net square{1, b, 1, c, (d + b * c) / 2, b * d, 1, c * d, 1};
                if (net == square && std::min({b, c, d}) < 0)
                    return true;
            }
    return false;
}

// The sentinel 2 records that subdivision did not decide this child.
// A negative witness in either child still proves a negative minimum.
int minimum(const Net &net, unsigned depth = 0) {
    const int corner = std::min({net[0], net[2], net[6], net[8]});
    if (corner < 0)
        return -1;
    if (*std::min_element(net.begin(), net.end()) >= 0)
        return corner > 0 ? 1 : 0;
    if (depth == 0 && square_with_zero(net))
        return 0;
    if (depth == 12)
        return 2;
    const int a = minimum(half(net, false, depth % 2 != 0), depth + 1);
    if (a < 0)
        return -1;
    const int b = minimum(half(net, true, depth % 2 != 0), depth + 1);
    if (b < 0)
        return -1;
    return a == 2 || b == 2 ? 2 : std::min(a, b);
}

std::pair<int, int> signs(AreaRelation r) {
    switch (r) {
    case AreaRelation::below: return {-1, -1};
    case AreaRelation::touches_from_below: return {-1, 0};
    case AreaRelation::equal: return {0, 0};
    case AreaRelation::crosses: return {-1, 1};
    case AreaRelation::touches_from_above: return {0, 1};
    case AreaRelation::above: return {1, 1};
    }
    return {3, 3};
}
} // namespace

int main() {
    constexpr int count = 19683; // 3^9
    int unresolved = 0;
    for (int code = 0; code < count; ++code) {
        Net net;
        AreaSurface surface;
        int digits = code;
        for (std::size_t i = 0; i < net.size(); ++i) {
            net[i] = digits % 3 - 1;
            surface.coefficients[i / 3][i % 3] = net[i];
            digits /= 3;
        }
        const auto [lo, hi] = signs(surface.classify());
        const int first = minimum(net);
        for (auto &n : net)
            n = -n;
        const int second = minimum(net);
        if (first == 2 || second == 2) {
            ++unresolved;
            continue;
        }
        if (first != lo || -second != hi) {
            std::cerr << "sign mismatch for net " << code << '\n';
            return 1;
        }
    }
    std::cout << count - unresolved << " nets verified, " << unresolved << " unresolved\n";
    return unresolved != 0;
}
