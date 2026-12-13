#include <glyphometry/fixed_font.hpp>

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace glyphometry;

void check(const std::filesystem::path &path) {
    const VariableFont exact(path);
    const FixedFont grid(FontFace::map_immutable(path));
    const auto &space = exact.space();
    if (space.axes().size() != grid.axis_count())
        throw std::runtime_error("axis count mismatch");

    std::vector<Rational> location;
    for (const auto &a : space.axes())
        location.push_back(a.default_value);
    for (std::size_t i = 0; i < grid.axis_count(); ++i) {
        const auto &a = grid.axis(i);
        const auto &ref = space.axes()[i];
        if (a.tag != ref.tag || a.minimum != ref.minimum * 65536 || a.default_value != ref.default_value * 65536 ||
            a.maximum != ref.maximum * 65536)
            throw std::runtime_error("axis metadata mismatch");

        std::int64_t next = a.minimum;
        unsigned cells = 0;
        // Ascending intervals must form a partition with no holes or
        // overlaps. Monotonicity then reduces each cell to two checks
        // against the independently evaluated rational normalization.
        for (int t = -16384; t <= 16384; ++t) {
            const auto tick = static_cast<std::int16_t>(t);
            const auto range = grid.preimage(i, tick, tick);
            if (!range)
                continue;
            if (range->first != next || range->first > range->last)
                throw std::runtime_error("intervals do not partition the design axis");
            for (auto value : {range->first, range->last}) {
                location[i] = Rational(value, 65536);
                if (space.normalize_f2dot14(location)[i] * 16384 != tick || grid.normalize(i, value) != tick)
                    throw std::runtime_error("normalization mismatch on " + a.tag + " at " + std::to_string(value));
            }
            ++cells;
            next = std::int64_t(range->last) + 1;
        }
        if (next != std::int64_t(a.maximum) + 1)
            throw std::runtime_error("uncovered upper endpoint");
        location[i] = ref.default_value;
        std::cout << "font=" << path.stem().string() << " axis=" << i << " cells=" << cells
                  << " empty=" << 32769 - cells << " endpoints=" << cells * 2
                  << " values=" << next - a.minimum << '\n';
    }
}
} // namespace

int main(int argc, char **argv) try {
    if (argc < 2)
        throw std::invalid_argument("expected variable font paths");
    for (int i = 1; i < argc; ++i)
        check(argv[i]);
    if (!std::cout)
        throw std::runtime_error("report write failed");
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
