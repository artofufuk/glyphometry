#include "packet.hpp"
#include <iostream>

int main(int argc, char **argv) try {
    using namespace paired_example;
    if (argc < 3 || argc > 5) {
        std::cerr << "usage: glyphometry-paired-clearance fixtures output.json [threshold [depth]]\n";
        return 2;
    }
    const PairedClearanceQuery q{{-32, 32}, argc >= 4 ? threshold(argv[3]) : Rational(152),
                                argc == 5 ? depth(argv[4]) : 32u};
    const auto f = load(argv[1]);
    const auto result = paired_clearance(f.body, f.left, f.right, q);
    if (!result.proof) {
        std::cerr << result.reason << '\n';
        return 1;
    }
    const auto &p = *result.proof;
    const json::object query{{"shifts", interval(q.shifts)}, {"threshold", q.threshold.str()}, {"depth", q.depth}};
    const json::object proof{{"optimum_x", interval(p.optimum_x)}, {"optimum_gap", interval(p.optimum_gap)},
                             {"feasible_inner", interval(p.feasible_inner)}, {"feasible_outer", interval(p.feasible_outer)}};
    const json::object packet{{"schema", schema}, {"input", f.binding}, {"query", query}, {"proof", proof}};
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(argv[2], std::ios::binary);
    out << json::serialize(packet) << '\n';
    out.close();
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
