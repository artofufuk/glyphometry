#include <glyphometry/motion_evidence.hpp>

#include <boost/json.hpp>
#include <stdexcept>

namespace glyphometry::verification {
namespace {
boost::json::array dual_values(const std::vector<Rational>& values) {
    boost::json::array encoded;
    encoded.reserve(values.size());
    for (const auto& value : values)
        encoded.emplace_back(value.str());
    return encoded;
}
}

std::string encode_motion(const Inputs& inputs, const MotionResult& result) {
    if (result.status != MotionStatus::certified)
        throw std::invalid_argument("A certified contour motion result is required");
    const std::array<Rational, 6> identity{1, 0, 0, 1, 0, 0};
    if (inputs.comparison_upm == 0 || inputs.left.raw.units_per_em != inputs.comparison_upm ||
        inputs.right.raw.units_per_em != inputs.comparison_upm ||
        inputs.left.raw.frame != inputs.right.raw.frame ||
        inputs.left.transform != identity || inputs.right.transform != identity)
        throw std::invalid_argument("Contour motion evidence requires a common raw frame and units per em");

    namespace j = boost::json;
    j::array assignment;
    assignment.reserve(result.assignment.size());
    for (auto target : result.assignment)
        assignment.emplace_back(target);
    j::array edges;
    edges.reserve(result.optimal_edges.size());
    for (const auto& edge : result.optimal_edges)
        edges.emplace_back(j::array{edge.before, edge.after, edge.delta.x.str(), edge.delta.y.str()});
    const j::object proof{
        {"model", "directed-control-cycles/1"},
        {"objective", "sum-squared-translation/1"},
        {"cost", result.minimum_cost.str()},
        {"assignment", std::move(assignment)},
        {"row_dual", dual_values(result.row_dual)},
        {"column_dual", dual_values(result.column_dual)},
        {"optimal_edges", std::move(edges)}
    };
    return wrap_evidence(inputs, "contour-motion-v1", j::serialize(proof));
}
}
