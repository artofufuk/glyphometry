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

// With the right input empty, these four operations return the left operand.
void set_left_measures(MeasureCertificate &certificate, const RegionMeasures &measures) {
    for (auto op : {RegionOp::left, RegionOp::set_union, RegionOp::removed,
                    RegionOp::symmetric_difference})
        certificate.regions[static_cast<std::size_t>(op)] = measures;
}

json::value accepted_method(const Inputs &in, const MeasureCertificate &cert, const char *method) {
    auto evidence = encode_measure(in, cert);
    auto verdict = verify_serialized(encode_inputs(in), evidence);
    if (!verdict.accepted)
        throw std::runtime_error(verdict.reason);
    auto doc = json::parse(evidence);
    require(doc.at("proof").at("method") == method, "wrong encoded method");
    return doc;
}

void replay_moment_rules() {
    Inputs in;
    in.left.raw = shape({polygon({{-3, -2}, {1, -2}, {-3, 2}})});
    MeasureCertificate legacy;
    legacy.box = {-3, -2, 1, 2};
    legacy.tree = "6";
    set_left_measures(legacy, {{0, 16}, {-48, 16}, {-32, 32}, {}, {}});
    auto old_doc = accepted_method(in, legacy, "dyadic-hull-chords-v1");

    auto current = legacy;
    current.moment_rule = MomentRule::signed_integral;
    // Across x=0, the negative triangle has signed area -9/2 and the
    // positive triangle has area 1/2. The cell spans four units in y.
    set_left_measures(current, {{0, 16}, {-18, 2}, {-8, 8}, {}, {}});
    auto current_doc = accepted_method(in, current, "dyadic-hull-chords-v2");
    const auto inputs = encode_inputs(in);
    old_doc.at("proof").at("method") = "dyadic-hull-chords-v2";
    rejected(inputs, old_doc);
    current_doc.at("proof").at("method") = "dyadic-hull-chords-v1";
    rejected(inputs, current_doc);
    current_doc.at("proof").at("method") = "dyadic-hull-chords-v3";
    rejected(inputs, current_doc);
    current.moment_rule = static_cast<MomentRule>(17);
    bool refused = false;
    try {
        encode_measure(in, current);
    } catch (const std::invalid_argument &) {
        refused = true;
    }
    require(refused, "unknown moment rule encoded");

    // The lower-left quadrant is full, two quadrants are uncertain, and
    // the upper-right quadrant has zero area inside the triangle.
    in.left.raw = shape({polygon({{10, -4}, {14, -4}, {10, 0}})});
    legacy.box = {10, -4, 14, 0};
    legacy.max_depth = 1;
    legacy.tree = "#3660";
    set_left_measures(legacy, {{4, 12}, {44, 148}, {-36, -12},
                               MeasureInterval{Rational(11) / 3, 37}, MeasureInterval{-9, -1}});
    accepted_method(in, legacy, "dyadic-hull-chords-v1");
    current = legacy;
    current.moment_rule = MomentRule::signed_integral;
    set_left_measures(current, {{4, 12}, {44, 140}, {-28, -12},
                                MeasureInterval{10, 14}, MeasureInterval{-4, -1}});
    current_doc = accepted_method(in, current, "dyadic-hull-chords-v2");
    // Both quotient intervals extend beyond the root. Accepting the
    // unclipped interval would lose the method's centroid guarantee.
    current_doc.at("proof").at("regions").at("left").at("centroid").as_array()[0] =
        json::array{"11/3", "35"};
    rejected(encode_inputs(in), current_doc);
}

void run_replay() {
    Inputs in;
    in.left.raw = shape({rect(0, 0, 8, 6)});
    in.right.raw = shape({polygon({{0, 0}, {2, 0}, {2, -2}, {4, -2}, {4, 0}, {8, 0}, {8, 6}, {0, 6}})});
    const auto inputs = encode_inputs(in);
    const auto cert = run(in.left.raw, in.right.raw);
    require(cert.moment_rule == MomentRule::signed_integral, "producer emitted legacy moment rule");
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
        replay_moment_rules();
        run_replay();
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
