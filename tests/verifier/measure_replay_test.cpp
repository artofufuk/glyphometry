#include "measure_fixtures.hpp"
#include <glyphometry/measure_evidence.hpp>
#include <boost/json.hpp>
#include <iostream>

namespace {
using namespace measure_examples;
using namespace glyphometry::verification;
namespace json = boost::json;

void rejected(const std::string &inputs, const json::value &evidence) {
    auto verdict = verify_serialized(inputs, json::serialize(evidence));
    require(!verdict.accepted, "tampered certificate accepted");
}

void run_replay() {
    Inputs in;
    in.left.raw = shape({rect(0, 0, 8, 6)});
    in.right.raw = shape({polygon({{0, 0}, {2, 0}, {2, -2}, {4, -2}, {4, 0}, {8, 0}, {8, 6}, {0, 6}})});
    const auto inputs = encode_inputs(in);
    const auto cert = run(in.left.raw, in.right.raw);
    const auto &added = cert.regions[4];
    exact(added.area, 4);
    exact(added.centroid_x.value(), 3);
    exact(added.centroid_y.value(), -1);
    auto evidence = encode_measure(in, cert);
    auto valid = verify_serialized(inputs, evidence);
    if (!valid.accepted)
        throw std::runtime_error(valid.reason);
    const auto original = json::parse(evidence);
    auto mutate = [&](auto action) {
        auto doc = original;
        action(doc.as_object().at("proof").as_object());
        rejected(inputs, doc);
    };
    mutate([](auto &p) { p.at("tree").as_string().pop_back(); });
    mutate([](auto &p) { p.at("tree").as_string().push_back('0'); });
    mutate([](auto &p) { p.at("tree") = "9"; });
    mutate([](auto &p) { p.at("tree") = std::string(65534, '0'); });
    mutate([](auto &p) { p.at("tree") = "4"; });
    mutate([](auto &p) { p.at("box").as_array()[2] = "7"; });
    mutate([](auto &p) { p.at("max_depth") = 0; });
    mutate([](auto &p) {
        p.at("regions").as_object().at("added").as_object().at("moment_y").as_array()[0] = "4";
    });
    mutate([](auto &p) {
        p.at("regions").as_object().at("intersection").as_object().at("area").as_array()[1] = "47";
    });
    mutate([](auto &p) { p.at("regions").as_object().at("union").as_object().at("centroid") = nullptr; });
    auto malformed = original;
    malformed.as_object().at("binding").as_object().at("comparison_upm") = 500;
    rejected(inputs, malformed);
    auto other = in;
    other.left.raw.contours[0] = rect(1, 0, 8, 6);
    rejected(encode_inputs(other), original);
    auto wrong_label = original;
    wrong_label.as_object().at("proof").as_object().at("tree").as_string().back() = '0';
    rejected(inputs, wrong_label);
    // Independent replay uses direct Bernstein blossoms and vertical ray
    // crossing. Include zero-length and rational control points together.
    in.left.raw =
        shape({{{{-2, -1}, {-1, Rational(5) / 3}, {1, Rational(4) / 3}, {2, -1}}, {{2, -1}, {-2, -1}}},
               {{{0, -1}, {0, -1}}}});
    in.right.raw = shape({{{{-2, 0}, {0, 3}, {2, 0}}, {{2, 0}, {-2, 0}}}});
    MeasureLimits lim;
    lim.max_depth = 4;
    lim.curve_depth = 3;
    auto curved = run(in.left.raw, in.right.raw, lim);
    auto curved_inputs = encode_inputs(in);
    auto doc = encode_measure(in, curved);
    auto checked = verify_serialized(curved_inputs, doc);
    if (!checked.accepted)
        throw std::runtime_error(checked.reason);
    auto truncated = json::parse(doc);
    auto &tree = truncated.as_object().at("proof").as_object().at("tree").as_string();
    require(tree.find('8') != json::string::npos, "missing both-uncertain cell");
    tree.erase(tree.find('8'), 1);
    rejected(curved_inputs, truncated);
    VerifyLimits vlim;
    vlim.winding_visits = 1;
    require(!verify_serialized(curved_inputs, doc, vlim).accepted, "verifier node budget");
}
} // namespace

int main() {
    try {
        run_replay();
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
