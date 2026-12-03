#include "measure_wire.hpp"
#include <glyphometry/measure_evidence.hpp>

namespace glyphometry::verification {
namespace {
namespace json = boost::json;

constexpr char cell_extrema_method[] = "dyadic-hull-chords-v1";
constexpr char signed_integral_method[] = "dyadic-hull-chords-v2";

const char *method_name(MomentRule rule) {
    switch (rule) {
    case MomentRule::cell_extrema: return cell_extrema_method;
    case MomentRule::signed_integral: return signed_integral_method;
    }
    throw std::invalid_argument("unknown measurement moment rule");
}

MomentRule parse_method(const json::value &method) {
    if (method == cell_extrema_method) return MomentRule::cell_extrema;
    if (method == signed_integral_method) return MomentRule::signed_integral;
    throw std::invalid_argument("unknown measurement method");
}

json::value interval(const MeasureInterval &i) { return json::array{i.lower.str(), i.upper.str()}; }

json::object fields(const std::array<RegionMeasures, 7> &regions) {
    static constexpr const char *names[] = {
        "left", "right", "union", "intersection", "added", "removed", "symmetric_difference"};
    json::object out;
    for (std::size_t i = 0; i < regions.size(); ++i) {
        const auto &r = regions[i];
        json::value centroid;
        if (r.centroid_x && r.centroid_y)
            centroid = json::array{interval(*r.centroid_x), interval(*r.centroid_y)};
        out[names[i]] = json::object{{"area", interval(r.area)},
                                     {"moment_x", interval(r.moment_x)},
                                     {"moment_y", interval(r.moment_y)},
                                     {"centroid", std::move(centroid)}};
    }
    return out;
}

json::object units() {
    return {{"area", "comparison_unit^2"},
            {"first_moment", "comparison_unit^3"},
            {"centroid", "comparison_unit"}};
}
} // namespace

boost::json::value measure_payload(const MeasureCertificate &cert) {
    json::array box;
    for (const auto &x : cert.box)
        box.push_back(json::value(x.str()));
    return json::object{{"method", method_name(cert.moment_rule)},
                        {"curve_depth", cert.curve_depth},
                        {"max_depth", cert.max_depth},
                        {"box", std::move(box)},
                        {"tree", cert.tree},
                        {"units", units()},
                        {"regions", fields(cert.regions)}};
}

std::string encode_measure(const Inputs &inputs, const MeasureCertificate &cert) {
    return wrap_evidence(inputs, "filled-measure-v1", json::serialize(measure_payload(cert)));
}

void check_measure(const Outline &a, const Outline &b, const json::value &payload,
                   internal::Budget &budget) {
    using namespace internal;
    auto &o = object(payload, {"method", "curve_depth", "max_depth", "box", "tree", "units", "regions"});
    const MomentRule rule = parse_method(o.at("method"));
    need(o.at("units") == units(), "wrong measurement convention");
    auto d = index(o.at("curve_depth"), 5);
    auto m = index(o.at("max_depth"), 12);
    const auto &tree = o.at("tree").as_string();
    need(!tree.empty() && tree.size() <= 65533, "measurement tree size");
    const auto regions = replay_measure_tree(a, b, static_cast<unsigned>(d), static_cast<unsigned>(m),
                                             o.at("box"), {tree.data(), tree.size()}, rule, budget);
    need(o.at("regions") == fields(regions), "incorrect area, first moment, or centroid");
}
} // namespace glyphometry::verification
