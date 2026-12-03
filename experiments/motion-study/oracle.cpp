#include "../natural-corpus/common.hpp"
#include <algorithm>
#include <numeric>

// Enumerate the few contour permutations of the fixed DejaVu examples.
// Each offset is derived from a proposed seam and compared point by point.
namespace {
using namespace nc;

std::optional<Point> offset(const Contour &a, const Contour &b) {
    if (a.empty() || a.size() != b.size()) return {};
    for (std::size_t seam = 0; seam < b.size(); ++seam) {
        Point d{b[seam][0].x - a[0][0].x, b[seam][0].y - a[0][0].y};
        bool matches = true;
        for (std::size_t i = 0; matches && i < a.size(); ++i) {
            const auto &s = a[i], &t = b[(i + seam) % b.size()];
            matches = s.size() == t.size();
            for (std::size_t j = 0; matches && j < s.size(); ++j)
                matches = s[j].x + d.x == t[j].x && s[j].y + d.y == t[j].y;
        }
        if (matches) return d;
    }
    return {};
}

j::object observe(const Font &old, const Font &newer, GlyphId before, GlyphId after) {
    auto a = old.outline(before), b = newer.outline(after);
    const auto n = a.contours.size();
    require(n == b.contours.size() && n > 0 && n <= 4 && a.units_per_em == b.units_per_em,
            "Unexpected fixed-panel topology or units");
    std::vector<unsigned> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::optional<Rational> best;
    j::array candidates;
    std::size_t examined = 0, ties = 0;
    do {
        ++examined;
        Rational cost{};
        j::array shifts, assignment;
        for (std::size_t i = 0; i < n; ++i) {
            auto delta = offset(a.contours[i], b.contours[order[i]]);
            if (!delta) break;
            cost += delta->x * delta->x + delta->y * delta->y;
            shifts.emplace_back(j::array{delta->x.str(), delta->y.str()});
            assignment.emplace_back(order[i]);
        }
        if (shifts.size() != n) continue;
        candidates.emplace_back(j::object{{"assignment", assignment}, {"shifts", shifts}, {"cost", cost.str()}});
        if (!best || cost < *best) {
            best = cost;
            ties = 1;
        } else if (cost == *best) ++ties;
    } while (std::next_permutation(order.begin(), order.end()));
    require(best.has_value(), "No feasible permutation");
    return {{"before_gid", before}, {"after_gid", after}, {"permutations_examined", examined},
            {"feasible", candidates}, {"minimum", best->str()}, {"optimal_assignments", ties}};
}
} // namespace

int main(int argc, char **argv) {
    try {
        require(argc == 3, "Expected fixture root and output path");
        const fs::path fixtures = argv[1];
        Font before(fixtures / "historical/DejaVuSans-2.35.ttf"), after(fixtures / "historical/DejaVuSans-2.36.ttf");
        require(before.sha256() == "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22" &&
                after.sha256() == "511f7641ba7f59b2fc6bef4a53e4cc7ee1b0fbe8aae4a097a875d32af07b7d2d", "Source mismatch");
        j::object report{{"schema","glyphometry.motion-permutations/1"},
                         {"font_sha256", j::array{before.sha256(), after.sha256()}}};
        report["initial"] = observe(before, after, 6199, 6211);
        report["medial"] = observe(before, after, 6200, 6212);
        report["lira"] = observe(before, after, 2959, 2960);
        save(argv[2], report);
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
