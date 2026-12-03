#include "report.hpp"
#include <glyphometry/measure_evidence.hpp>

#include <charconv>
#include <iostream>

namespace {
const char *reason(glyphometry::MeasureStop stop) {
    using enum glyphometry::MeasureStop;
    switch (stop) {
    case complete:
        return "complete";
    case depth_limit:
        return "depth_limit";
    case cell_limit:
        return "cell_limit";
    case work_limit:
        return "work_limit";
    case invalid_outline:
        return "invalid_outline";
    case incompatible_frame:
        return "incompatible_frame";
    case coordinate_bits:
        return "coordinate_bits";
    case segment_limit:
        return "segment_limit";
    case piece_limit:
        return "piece_limit";
    case invalid_limits:
        return "invalid_limits";
    case cancelled:
        return "cancelled";
    }
    throw std::logic_error("unknown measurement stop reason");
}
} // namespace

int main(int argc, char **argv) {
    using namespace glyphometry;
    try {
        if (argc < 3 || argc > 5)
            throw std::invalid_argument("Usage: glyphometry-measure A.json B.json [depth] [--inputs]");
        MeasureLimits limits;
        bool inputs_only = false, have_depth = false;
        for (int i = 3; i < argc; ++i) {
            std::string_view arg = argv[i];
            if (arg == "--inputs" && !inputs_only)
                inputs_only = true;
            else {
                auto [ptr, ec] = std::from_chars(arg.data(), arg.data() + arg.size(), limits.max_depth);
                if (have_depth || ec != std::errc{} || ptr != arg.data() + arg.size() ||
                    limits.max_depth > 12)
                    throw std::invalid_argument("Expected one depth in [0,12] and optional --inputs");
                have_depth = true;
            }
        }
        verification::Inputs inputs;
        inputs.left.raw = cli::read_outline(argv[1], &inputs.left.source_sha256);
        inputs.right.raw = cli::read_outline(argv[2], &inputs.right.source_sha256);
        inputs.comparison_upm = inputs.left.raw.units_per_em;
        for (auto side : {&inputs.left, &inputs.right})
            side->snapshot_method = "outline-json-schema-1";
        inputs.mapping = "whole-outlines-in-input-order";
        if (inputs.left.raw.units_per_em != inputs.right.raw.units_per_em ||
            inputs.left.raw.frame != inputs.right.raw.frame)
            throw std::invalid_argument("Whole-outline measurement requires a common frame and UPM");
        if (inputs_only)
            std::cout << verification::encode_inputs(inputs) << '\n';
        else {
            auto result = measure_regions(inputs.left.raw, inputs.right.raw, limits);
            boost::json::object metadata{{"status", result.certificate ? "bounded" : "unavailable"},
                                         {"stop", reason(result.stop)},
                                         {"checked", "not_run"},
                                         {"cells", result.cells},
                                         {"charged_piece_checks", result.work},
                                         {"pieces", result.pieces},
                                         {"max_cells", limits.max_cells},
                                         {"max_work", limits.max_work},
                                         {"max_depth", limits.max_depth},
                                         {"curve_depth", limits.curve_depth}};
            std::cerr << boost::json::serialize(metadata) << '\n';
            if (!result.certificate)
                return 3;
            std::cout << verification::encode_measure(inputs, *result.certificate) << '\n';
        }
        if (!std::cout)
            throw std::runtime_error("Could not write measurement output");
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
