#include "glyf.hpp"

#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace glyphometry::sfnt;
using Data = std::vector<std::uint8_t>;

void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}

template <class F> void rejects(F run, const char *why) {
    try {
        run();
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error(why);
}

void offsets(bool wide) {
    // An unaligned start, four or eight full blocks, then a three-entry tail.
    constexpr unsigned count = 35;
    const unsigned width = wide ? 4 : 2;
    const auto middle = wide ? 0x80000000u : 0x8000u;
    const auto scale = wide ? 1u : 2u;
    Data data(1 + width * count);
    const Bytes bytes{std::span(data).subspan(1)};
    const auto value = [&](unsigned i) { return middle - 8 + i / 2; };
    const auto write = [&](unsigned i, unsigned entry) {
        for (unsigned j = 0; j < width; ++j)
            data[1 + width * i + j] = static_cast<std::uint8_t>(entry >> (8 * (width - j - 1)));
    };
    for (unsigned i = 0; i < count; ++i)
        write(i, value(i));
    const auto limit = scale * value(count - 1);
    {
        const GlyphOffsets entries(bytes, count, wide, limit);
        for (unsigned i = 0; i < count; ++i)
            check(entries[i] == scale * value(i), "offset scale or byte order");
    }
    rejects([&] { (void)GlyphOffsets(bytes, count, wide, limit - 1); }, "terminal offset exceeds limit");
    for (unsigned i = 1; i < count; ++i) {
        write(i, value(i - 1) - 1);
        rejects([&] { (void)GlyphOffsets(bytes, count, wide, limit); }, "missed descending pair");
        write(i, value(i));
    }
}

void coordinates() {
    // All sixteen combinations of word, negative byte, positive byte and
    // unchanged coordinate, twice. The last three flags share a single run.
    constexpr std::array<unsigned, 4> bits{0, 2, 18, 16};
    constexpr std::array<int, 4> dx{-32768, -255, 254, 0}, dy{32767, -129, 255, 0};
    Data data(14);
    data[11] = 34;
    std::vector<FixedPoint> expected;
    FixedPoint point{};
    for (unsigned i = 0; i < 32; ++i) {
        const auto x = i % 4, y = (i / 4 + i) % 4;
        data.push_back(static_cast<std::uint8_t>(bits[x] | (bits[y] << 1)));
        point.x += dx[x];
        point.y += dy[y];
        expected.push_back(point);
    }
    data.insert(data.end(), {0x39, 2});
    expected.insert(expected.end(), 3, point);
    for (int i = 0; i < 8; ++i)
        data.insert(data.end(), {0x80, 0, 255, 254});
    for (unsigned i = 0; i < 32; ++i) {
        const auto y = (i / 4 + i) % 4;
        if (!y)
            data.insert(data.end(), {0x7f, 0xff});
        else if (y != 3)
            data.push_back(y == 1 ? 129 : 255);
    }
    GridOutline grid;
    std::size_t count = 0;
    read_grid_into({data}, 1, count, grid);
    check(grid.points == expected && count == expected.size(), "coordinate streams");
    const auto exact = read_simple({data}, 1, count);
    check(grid.flags == exact.flags && grid.ends == exact.ends, "expanded topology");
    for (std::size_t i = 0; i < expected.size(); ++i)
        check(exact.points.at(i) == Point{expected[i].x, expected[i].y}, "scalar coordinate stream");
    read_grid_into({}, 0, count, grid);
    check(grid.points.empty() && grid.flags.empty() && grid.ends.empty(), "stale outline");
    data.pop_back();
    rejects([&] { read_grid_into({data}, 1, count, grid); }, "truncated coordinates");
}
} // namespace

int main() {
    try {
        offsets(false);
        offsets(true);
        coordinates();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
